Vita-Wind Converter
===================

Makes the files Vita-Wind needs from your own copy of Morrowind. You do this once.

You need Morrowind and about 4 GB of free space. Nothing else has to be installed. The Steam version is recommended: it is
the one this is tested with. Others, such as GOG's, should work too.

1. Unzip it all (Windows: right-click the zip, Extract All), then start it:
     Windows   double-click Windows.bat. If Windows warns that it doesn't know the program: More info, then Run anyway.
     Mac       double-click Mac.command. If the Mac says it can't be opened: System Settings > Privacy & Security,
               then Open Anyway, at the bottom.
     Linux     sh Linux.sh
   The first time it fetches what it needs (about 100 MB) into its own folder. Delete that folder and all of it is gone.

2. Choose your Morrowind folder: the one the game is installed in, with Morrowind.exe and a folder named Data Files in
   it. "Find it for me" looks in the usual places:
     Steam     Steam/steamapps/common/Morrowind
     GOG       GOG Games/Morrowind
     Mac       in CrossOver, Whisky or Wine, on the bottle's drive C. Or copy the whole folder over from a PC.
   Choose where to save, then press Convert. With both add-ons it takes about 5 minutes on a fast computer, up to half an
   hour or so on an older one: it says how long is left. Your Morrowind folder is only read.

   More processor cores make it faster, and each needs about 2 GB of free memory. It starts with as many as there is
   memory for; change it with - and +, also while it works. Closing your browser makes room for more.

3. Copy the "vitawind" folder it makes to ux0:data on the Vita, so that there is a ux0:data/vitawind/data/game.json.
   Then copy Morrowind's "Data Files" folder to ux0:data/vitawind, so that there is a
   ux0:data/vitawind/Data Files/Morrowind.bsa. With OpenMW's Vita port installed you can skip that: its copy is used.
   In VitaShell, press Select to copy over USB.

4. Install vitawind.vpk with VitaShell and start Vita-Wind. If anything is missing or in the wrong place, it says what.

Convert again only when you add an add-on, or if a new Vita-Wind asks for it. Your saves are kept either way.
