Aurora Exit
===========

A DashLaunch plugin: when a game or app exits to the dashboard, it relaunches Aurora instead.

Needs: BadUpdate with XeUnshackle (its DashLaunch loads plugins and its hypervisor patches let a plugin patch xam),
or an RGH/JTAG console with DashLaunch.

Setup
1. Copy aurora_exit.xex and aurora_exit.ini to the root of your USB stick.
2. Edit aurora_exit.ini: "target" is Aurora's .xex. Leave dry_run = yes for now.
3. In launch.ini (beside XeUnshackle's DashLaunch), under [Plugins], add:
       plugin1 = Usb:\aurora_exit.xex
   (use the next free pluginN if plugin1 is taken).
4. Run the exploit as usual, reach Aurora, then read aurora_exit.log on the stick. It should show both xam functions
   found, their original words, and "dry run: nothing patched".
5. Set dry_run = no, run the exploit again, launch a game and quit it. The log shows
   "terminate: from ... -> Aurora" or "launch: ... -> Aurora", and you're back in Aurora.

To turn it off: enabled = no, or remove the pluginN line.

Not caught: a game that hangs or crashes never exits, so hold the power button as before.
