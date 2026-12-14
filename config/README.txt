Aurora Exit
===========

A DashLaunch plugin: when a game or app exits to the dashboard, it relaunches Aurora instead.

Needs: BadUpdate with XeUnshackle as the payload (its DashLaunch loads plugins, and its hypervisor patches let a
plugin patch xam), or an RGH/JTAG console with DashLaunch.

Setting up a BadUpdate stick
1. Install XeUnshackle as its README says: its files go on the stick and its .xex becomes
   BadUpdatePayload\default.xex.
2. If Aurora was BadUpdatePayload\default.xex, keep it in that folder as Aurora.xex. Its Data, Skins, Plugins and
   User folders stay beside it, so your library and settings carry over.
3. Copy aurora_exit.xex and aurora_exit.ini to the root of the stick. aurora_exit.ini's target is
   Usb:\BadUpdatePayload\Aurora.xex; change it if Aurora is elsewhere. Leave dry_run = yes for now.
4. In XeUnshackle's launch.ini at the root of the stick, add the two lines in launch.ini.example, each under its
   own section: Default under [Paths], aurora_exit.xex in an empty pluginN slot under [Plugins].
5. Run the exploit. XeUnshackle's screen comes up; press Back. DashLaunch loads the plugins and goes to Aurora.
6. Read aurora_exit.log on the stick. It should show both xam functions found, their original words, the
   trampolines and patches, and "dry run: nothing patched".
7. Set dry_run = no and run the exploit again. The log ends with "hooked" twice and "ready". Launch a game and quit
   it: the log shows "terminate: from ... -> Aurora" or "launch: ... -> Aurora", and you're back in Aurora.

If the screen goes black when you leave XeUnshackle, blank the plugin's pluginN line and try again: if you then
reach Aurora, the plugin is at fault (send aurora_exit.log); if not, check Default under [Paths].

To turn it off: enabled = no, or blank its pluginN line.

Not caught: a game that hangs or crashes never exits, so hold the power button as before.
