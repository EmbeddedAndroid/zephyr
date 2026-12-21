/* SPDX-License-Identifier: Apache-2.0 */

#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/sys/sys_io.h>
#include <string.h>
#include "ramlog.h"
#include <hexagon_vm.h>

#define SMEM_CHANNEL        510U
#define TCSR_SMEM_LOCK      DT_REG_ADDR(DT_NODELABEL(tcsr_smem_lock))
#define SMEM_LOCK_OWNER     2U
#define SMEM_BASE           DT_REG_ADDR(DT_NODELABEL(smem))
#define SMEM_SIZE           DT_REG_SIZE(DT_NODELABEL(smem))
#define SMEM_TOC_OFFSET     (SMEM_SIZE - 0x1000U)
#define SMEM_TOC_MAGIC      0x434f5424U /* "$TOC" */
#define SMEM_PART_MAGIC     0x54525024U /* "$PRT" */
#define SMEM_CANARY         0xa5a5U
#define SMP2P_MAGIC         0x504d5324U /* "$SMP" */
#define SMP2P_ITEM_ADSP_OUT 443U
#define HOST_APPS           0U
#define HOST_ADSP           2U

#define LPASS_QDSP6SS_IPC DT_REG_ADDR(DT_NODELABEL(lpass_ipc))
#define IPC_APSS_SMP2P    BIT(6)

#define SMP2P_READY         BIT(1)
#define SMP2P_STOP_ACK      BIT(3)
#define SMP2P_STOP          BIT(0) /* in the apps "master-kernel" entry */
#define SMP2P_ITEM_APPS_OUT 429U
#define SMP2P_MAX_ENTRY     16U

BUILD_ASSERT(SMEM_SIZE >= 0x1000U);

struct ptable_entry {
	uint32_t offset;
	uint32_t size;
	uint32_t flags;
	uint16_t host0;
	uint16_t host1;
	uint32_t cacheline;
	uint32_t reserved[7];
} __packed;

struct ptable {
	uint32_t magic;
	uint32_t version;
	uint32_t num_entries;
	uint32_t reserved[5];
	struct ptable_entry entry[];
} __packed;

struct part_header {
	uint32_t magic;
	uint16_t host0;
	uint16_t host1;
	uint32_t size;
	uint32_t offset_free_uncached;
	uint32_t offset_free_cached;
	uint32_t reserved[3];
} __packed;

struct private_entry {
	uint16_t canary;
	uint16_t item;
	uint32_t size;
	uint16_t padding_data;
	uint16_t padding_hdr;
	uint32_t reserved;
} __packed;

struct smp2p_item {
	uint32_t magic;
	uint32_t version_features;
	uint16_t local_pid;
	uint16_t remote_pid;
	uint16_t total_entries;
	uint16_t valid_entries;
	uint32_t flags;
	struct {
		char name[16];
		uint32_t value;
	} entries[];
} __packed;

static volatile struct smp2p_item *outgoing;
static volatile uint32_t *slave;

static void notify_linux(uint32_t value)
{
	*slave = value;
	zhex_cache_clean((const void *)outgoing,
			 sizeof(*outgoing) +
				 outgoing->total_entries * sizeof(outgoing->entries[0]));
	sys_write32(IPC_APSS_SMP2P, LPASS_QDSP6SS_IPC);
	__asm__ volatile("syncht" ::: "memory");
}

static volatile struct part_header *find_partition(void)
{
	const volatile struct ptable *pt =
		(const volatile struct ptable *)(SMEM_BASE + SMEM_TOC_OFFSET);

	if (pt->magic != SMEM_TOC_MAGIC) {
		return NULL;
	}
	for (uint32_t i = 0; i < pt->num_entries && i < 32; i++) {
		const volatile struct ptable_entry *e = &pt->entry[i];
		volatile struct part_header *ph;

		if (!((e->host0 == HOST_APPS && e->host1 == HOST_ADSP) ||
		      (e->host0 == HOST_ADSP && e->host1 == HOST_APPS))) {
			continue;
		}
		if (!IS_ALIGNED(e->offset, 4) || e->offset > SMEM_TOC_OFFSET ||
		    e->size > SMEM_TOC_OFFSET - e->offset || e->size < sizeof(*ph)) {
			return NULL;
		}
		ph = (volatile struct part_header *)(SMEM_BASE + e->offset);
		if (ph->magic == SMEM_PART_MAGIC && ph->size == e->size && ph->host0 == e->host0 &&
		    ph->host1 == e->host1 && ph->offset_free_cached <= e->size &&
		    IS_ALIGNED(ph->offset_free_uncached, 4) &&
		    ph->offset_free_uncached >= sizeof(*ph) &&
		    ph->offset_free_uncached <= ph->offset_free_cached) {
			return ph;
		}
	}
	return NULL;
}

static int find_item(volatile struct part_header *ph, uint16_t id, volatile void **data)
{
	uintptr_t p = (uintptr_t)ph + sizeof(*ph);
	uintptr_t end = (uintptr_t)ph + ph->offset_free_uncached;

	while (p < end) {
		const volatile struct private_entry *pe = (const volatile void *)p;

		if (end - p < sizeof(*pe) || pe->canary != SMEM_CANARY) {
			return -EINVAL;
		}
		p += sizeof(*pe);
		if (pe->padding_hdr > end - p) {
			return -EINVAL;
		}
		p += pe->padding_hdr;
		if (!IS_ALIGNED(p, 4) || pe->size > end - p || pe->padding_data > pe->size) {
			return -EINVAL;
		}
		if (pe->item == id) {
			*data = (volatile void *)p;
			return pe->size - pe->padding_data;
		}
		p += pe->size;
	}
	return -ENOENT;
}

static int init_channel(volatile struct part_header *ph)
{
	const size_t size = sizeof(struct qrb2210_channel);
	volatile struct private_entry *pe;
	volatile void *data;
	int bytes;

	for (int i = 0; i < 100000; ++i) {
		sys_write32(SMEM_LOCK_OWNER, TCSR_SMEM_LOCK);
		__asm__ volatile("syncht" ::: "memory");
		if (sys_read32(TCSR_SMEM_LOCK) == SMEM_LOCK_OWNER) {
			goto locked;
		}
		arch_spin_relax();
	}
	return -EBUSY;

locked:
	if (find_partition() != ph) {
		bytes = -EINVAL;
		goto out;
	}
	bytes = find_item(ph, SMEM_CHANNEL, &data);
	if (bytes == -ENOENT) {
		if (ph->offset_free_cached - ph->offset_free_uncached < sizeof(*pe) + size) {
			bytes = -ENOMEM;
			goto out;
		}
		pe = (volatile void *)((uintptr_t)ph + ph->offset_free_uncached);
		pe->item = SMEM_CHANNEL;
		pe->size = size;
		pe->padding_data = 0;
		pe->padding_hdr = 0;
		pe->reserved = 0;
		pe->canary = SMEM_CANARY;
		data = pe + 1;
		*(volatile uint32_t *)data = 0;
		zhex_cache_clean((const void *)pe, sizeof(*pe) + sizeof(uint32_t));
		ph->offset_free_uncached += sizeof(*pe) + size;
		zhex_cache_clean((const void *)ph, sizeof(*ph));
	} else if (bytes != size || *(volatile uint32_t *)data != QRB2210_LOG_MAGIC) {
		bytes = -EBUSY;
		goto out;
	}
	bytes = 0;
out:
	__asm__ volatile("syncht" ::: "memory");
	sys_write32(0, TCSR_SMEM_LOCK);
	if (bytes == 0) {
		qrb2210_log_init(data);
	}
	return bytes;
}

static volatile uint32_t *find_entry(volatile struct part_header *ph, uint16_t id, const char *name)
{
	volatile struct smp2p_item *item;
	volatile void *data;
	int size = find_item(ph, id, &data);

	if (size < (int)sizeof(*item)) {
		return NULL;
	}
	item = data;
	if (item->magic != SMP2P_MAGIC || item->total_entries > SMP2P_MAX_ENTRY ||
	    item->valid_entries > item->total_entries ||
	    item->total_entries * sizeof(item->entries[0]) > size - sizeof(*item)) {
		return NULL;
	}
	for (size_t i = 0; i < item->valid_entries && i < SMP2P_MAX_ENTRY; i++) {
		if (strncmp((const char *)item->entries[i].name, name, 16) == 0) {
			if (id == SMP2P_ITEM_ADSP_OUT) {
				outgoing = item;
			}
			return &item->entries[i].value;
		}
	}
	return NULL;
}

#if defined(CONFIG_MULTITHREADING) && defined(CONFIG_SYS_CLOCK_EXISTS)
static volatile uint32_t *master;

static void check_stop(struct k_work *work)
{
	hexagon_vm_cache(hvmc_dccleaninva, (uintptr_t)master, sizeof(*master));
	hexagon_vm_cache(hvmc_l2kill, 0, 0);
	if (*master & SMP2P_STOP) {
		notify_linux(SMP2P_READY | SMP2P_STOP_ACK);
		return;
	}
	k_work_reschedule(k_work_delayable_from_work(work), K_MSEC(20));
}

static K_WORK_DELAYABLE_DEFINE(stop_poll, check_stop);
#endif

#define REGION(label)      DT_REG_ADDR(DT_NODELABEL(label))
#define REGION_SIZE(label) DT_REG_SIZE(DT_NODELABEL(label))
#define RW                 (__HVM_LINEAR_R | __HVM_LINEAR_W)
#define RAM_PAGES          (REGION_SIZE(sram0) / MB(4))
#define SMEM_PAGES         (SMEM_SIZE / MB(1))

BUILD_ASSERT(IS_ALIGNED(REGION(sram0), MB(4)) && IS_ALIGNED(REGION_SIZE(sram0), MB(4)));
BUILD_ASSERT(IS_ALIGNED(SMEM_BASE, MB(1)) && IS_ALIGNED(SMEM_SIZE, MB(1)));

BUILD_ASSERT(IS_ALIGNED(REGION(tcsr), KB(64)) && REGION_SIZE(tcsr) == KB(64));
BUILD_ASSERT(IS_ALIGNED(REGION(qdsp6ss), MB(1)) && REGION_SIZE(qdsp6ss) == MB(1));
BUILD_ASSERT(IS_ALIGNED(REGION(ssc), MB(1)) && REGION_SIZE(ssc) == MB(1));
BUILD_ASSERT(IS_ALIGNED(REGION(adsp_shared), KB(4)) && REGION_SIZE(adsp_shared) == KB(4));
BUILD_ASSERT(TCSR_SMEM_LOCK - REGION(tcsr) <= REGION_SIZE(tcsr) - sizeof(uint32_t));
BUILD_ASSERT(LPASS_QDSP6SS_IPC - REGION(qdsp6ss) <= REGION_SIZE(qdsp6ss) - sizeof(uint32_t));

static int map_regions(void)
{
	static struct hexagon_linear_entry map[RAM_PAGES + SMEM_PAGES + 5] __aligned(8);
	struct hexagon_linear_entry *entry = map;

	/* The boot VM caps translations at 4 MiB. A larger entry would alias RAM. */
	for (size_t i = 0; i < RAM_PAGES; i++) {
		uintptr_t addr = REGION(sram0) + i * MB(4);

		hexagon_linear_entry_set(entry++, addr, addr, __HVM_LINEAR_SIZE_4MB,
					 RW | __HVM_LINEAR_X, __HEXAGON_C_WB_L2, 0);
	}

	/* Strong device attributes survive the second (offset) translation. */
	for (size_t i = 0; i < SMEM_PAGES; i++) {
		uintptr_t addr = SMEM_BASE + i * MB(1);

		hexagon_linear_entry_set(entry++, addr, addr, __HVM_LINEAR_SIZE_1MB, RW,
					 __HEXAGON_C_DEV, 0);
	}
	hexagon_linear_entry_set(entry++, REGION(tcsr), REGION(tcsr), __HVM_LINEAR_SIZE_64KB, RW,
				 __HEXAGON_C_DEV, 0);
	hexagon_linear_entry_set(entry++, REGION(qdsp6ss), REGION(qdsp6ss), __HVM_LINEAR_SIZE_1MB,
				 RW, __HEXAGON_C_DEV, 0);
	hexagon_linear_entry_set(entry++, REGION(ssc), REGION(ssc), __HVM_LINEAR_SIZE_1MB, RW,
				 __HEXAGON_C_DEV, 0);
	hexagon_linear_entry_set(entry++, REGION(adsp_shared), REGION(adsp_shared),
				 __HVM_LINEAR_SIZE_4KB, RW, __HEXAGON_C_DEV, 0);
	zhex_cache_clean(map, sizeof(map));
	return hexagon_vm_newmap(map, VM_TRANS_TYPE_LINEAR, VM_TLB_INVALIDATE_TRUE);
}

static int smp2p_ready(void)
{
	volatile struct part_header *ph;
	int ret;

	if (map_regions() != 0) {
		return -EIO;
	}
	ph = find_partition();
	if (!ph) {
		return -ENODEV;
	}
	ret = init_channel(ph);
	if (ret != 0) {
		return ret;
	}
	slave = find_entry(ph, SMP2P_ITEM_ADSP_OUT, "slave-kernel");
	if (!slave) {
		return -ENOENT;
	}

	/* Linux must observe a falling edge if the previous firmware left ready high. */
	for (int i = 0; i < 20; ++i) {
		notify_linux(0);
		k_msleep(20);
	}
	for (int i = 0; i < 5; ++i) {
		notify_linux(SMP2P_READY);
		k_msleep(20);
	}
#if defined(CONFIG_MULTITHREADING) && defined(CONFIG_SYS_CLOCK_EXISTS)
	master = find_entry(ph, SMP2P_ITEM_APPS_OUT, "master-kernel");
	if (master) {
		k_work_schedule(&stop_poll, K_MSEC(20));
	}
#endif
	return 0;
}

SYS_INIT(smp2p_ready, APPLICATION, 0);
