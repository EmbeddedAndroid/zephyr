.. zephyr:code-sample:: uno-q-adsp
   :name: Arduino UNO Q ADSP shell

   Run the Zephyr shell on the Hexagon ADSP through a Linux pseudo-terminal.

Building and running
********************

Follow the Hexagon ADSP instructions for :zephyr:board:`arduino_uno_q`.
Use this sample in place of ``samples/hello_world``. Set a fresh build
identifier each time. Loading the sample interrupts onboard audio.
Reboot Linux to return to the stock firmware.

After connecting to ``/dev/ttyADSP0``, press Enter and check the version.

.. code-block:: console

   adsp:~$ kernel version
