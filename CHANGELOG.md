# Patch notes

What changed in each version, newest first. F10 and the first lines of the log show your version; please give it when you [report a problem](https://github.com/vinichenzo279-wq/mkw100/issues/new/choose).

Numbers: the middle one goes up with new features, the last one with fixes and smaller additions.

## 1.3.3 (2 January 2027)

Races of more than 12 racers can end differently than in 1.3.2. Races of 12 stay as in the original game, except on Very Hard and Impossible.

- **The three hard difficulties are clearly apart now.** Hard is as in the original game. **Very Hard** racers are faster, always drift and do tricks, and their speed no longer depends on you or on their place; in 1.3.2 the first ones still waited for you. **Impossible is the ultimate challenge**: its racers drive as fast as they can, and whoever is behind you gets faster still until they have caught you. It has no slider any more, and what you had set there no longer counts; Very Hard keeps its own (F10, Race, Advanced).
- **Fixed: a Grand Prix was much harder than its class**, since 1.1.0: Hard racers with 50cc, Very Hard ones with 100cc, Impossible ones with 150cc and 200cc. Now they are as in the original game: Easy with 50cc, Normal with 100cc, Hard with 150cc. 200cc, which the original does not have, is Very Hard. If you liked it the hard way: F10, Race, **CPU difficulty** counts in a Grand Prix too.
- **Fixed: eleven computer racers in a time trial.** You drive alone again, as in the original game.
- **"Every item can lie on the road" is off now**, so that the normal game is the original one. Do you want it back? F10, Items, **Every item can lie on the road**: "With more than 12 racers" is what it was. If you chose "Always" yourself, it stays. Item rain needs it, and says so in F10 when it is off.
- **New: your own limit for each item.** F10, Items, Advanced, **Most of each item**: how many bananas, shells, Bob-ombs and so on there may be in a race at once, from 0 (none at all) to 5,000. Mushrooms cannot go below 12, because a box gives one when there is no room for anything else. It counts from the next race. In very big races, or when you raise many kinds at once, it may be less than you asked for, because all items have to fit into the game's memory; the log says so. Only offline and in the base game. Many more items cost pictures a second.
- **New: how far a Bullet Bill takes you.** In races of more than 12 racers it now goes on until it has gained half of the field, as in the original game (five places of 12), or for 8 seconds at most. With hundreds of racers the 8 seconds come first. Until now the number of places was accidental. F10, Items, Advanced has two new settings: **Places a Bullet Bill gains** and **Longest time in a Bullet Bill**.
- **Fixed: after the finish your kart drove off the track into a wall** in big races. It headed for the place where it had started. Now it drives on along the road.
- **Fixed: on Retro Rewind's Dolphin Shoals the field started far behind the start line**, on a jump, in races of more than 12 racers. The same on two more of its tracks, where the floor at the line is an object and not part of the road.
- **Fixed: black shells, bananas and boxes** in races of more than 48 racers. A racer with a Blooper's ink in the face passed the darkness on to everything they threw, and it stayed on the item.
- **A crash in very long races of thousands of racers should be gone** ("Missing translated function"). An item that was dropped or taken away twice was counted twice, until the game's list of items was too short. It happened to a player after 20 minutes with 5,120 Donkey Kongs; thank you for the report. We could not make it happen here, so if you ever see it again, please send a report.
- **Fixed: the winning music for a bad place** in races of more than 255 racers. The 2,369th of 2,500 counted as the 65th.
- **Faster with many racers** (all by IchNukeDichWeg). Steps a second with 1,000 racers on a laptop (Ryzen 7 PRO 6850U, without a window): team races 24 -> 50, a race full of Bob-ombs 27 -> 39, Dry Dry Ruins 35 -> 38. Balloon battles of more than 12 racers and Rainbow Road are faster too, and races where all karts are solid a little. MKW100 also counts the cores of a PC correctly now, so processors without two threads for each core get more out of it.
- **Faster on tracks with moving floors, and when many racers have a star** (by IchNukeDichWeg). Karts on a moving part of the track no longer wait for each other. Steps a second with 1,000 racers on the same laptop, 1.3.2 and now: Ghost Valley 2 44 -> 49, Grumble Volcano 53 -> 58, Toad's Factory 59 -> 61, Coconut Mall 56 -> 58; Moo Moo Meadows with a star for everybody every 10 seconds 21 -> 22.
- **Faster in Ghost Valley 2**: blocks that fell no longer cost anything. With 1,000 racers they slowed the whole race down. F10, Race, Advanced, **Ghost Valley 2: loose blocks** leaves them out altogether, which helps in the first 20 seconds of very big races.
- **Fixed: races with very many Bob-ombs could end differently** on PCs with a different number of cores (by IchNukeDichWeg).
- **New: a button for your European game file** (Windows). MKW100 needs the European game (PAL). If your WiiCompiled has the American or Japanese one, press **Choose your European game file** in the MKW100 window: it unpacks the file into its own folder in a minute or two, and your WiiCompiled stays as it is. Until now WiiCompiled had to be removed and installed again for that.
- **Fixed: the build stopped after you chose another WiiCompiled folder**, with "unable to find a build program corresponding to Ninja" (Windows).
- **New: a report in one step** (Windows). When the game has to close because of an error that we should see, its window asks whether to copy a report. Press Yes: the MKW100 window opens with the report already copied, and you only paste it. Its second line now says which race it was: how many racers, which track, which mode, and how far it was.
- **When a menu cannot be shown, the error names the file that is missing**, if one could not be loaded. The log lists which archives (.szs) of the game and of your mods were loaded, apart from those of the karts, and the report says which mod folders the game found.
- **A wrong menu file of Retro Rewind is found before the build.** With another mod's UIAssets.szs in its folder the game closed at the character select and in the settings. And when the game cannot show a menu, it now names the mod's menu file and where to look for a wrong one.
- **Retro Rewind and Item Fever show only their own speedometer.** MKW100 drew a second, plain one next to it. Item Fever's is on from the start. Retro Rewind's is off until you turn it on in the game's menu: Settings, Race, Speedometer.
- **The bar no longer looks stuck while MKW100 installs** (Windows). A light stripe keeps running through it, and a clock next to it says how long it has been running. When nothing new has come for three minutes, the window says that MKW100 is still working on it, and it only says so while that is true. If animation effects are off in Windows, nothing moves, and the clock stays.
- **New: a shortcut on your desktop** (Windows). After the first installation the MKW100 window asks whether you want one. You have MKW100 already? Press **Shortcut on the desktop** under **Help**.
- **New: a MyStuff folder from the start** (Windows). Your own tracks, textures and music go in there, with the names of the game's files. Until now you had to make that folder yourself. Every installation and update makes an empty one in the folder of each game if there is none, and **My Stuff** under **Help** opens it. If you have one already, nothing in it is touched, also when you go back to the version before.
- **Fixed: many ordinary Miis were refused**, by My Mii ("marked invalid") and as computer racers. MKW100 looked at a bit in the Mii that the game itself ignores.
- **My Mii says which Miis it left out, and why** (Windows). Until now a Mii that the game can't use was just not there. And a whole list goes in at once now: **Copy all of them** has a button for the computer racers and one for the Miis that you choose from in the game. It also finds the Miis of a portable Dolphin that Wheel Wizard uses, and opens a whole folder.
- **The install guide has the steps** for your European game, for starting over, and for removing MKW100. The messages about WiiCompiled say what to press in Wheel Wizard.

## 1.3.2 (2 January 2027)

Two repairs. Races of more than 13 racers end differently than in 1.3.1, because of the first one. Races of 12 stay as in the original game.

- **Fixed: computer racers were too fast in big races.** The original game lets a computer racer who fell far behind drive faster for a while, until it has caught up. In big races nearly all of them counted as far behind the whole time and never slowed down again, so they drove faster than you even when nothing helped them. Now they drive near their normal speed, for a while a little slower and then a little faster, and they pass each other. Only who falls very far behind still catches up. With more than 255 racers, what the original does against a human who is far in front works in every moment now, not in one of four.
- **Still too fast, or too slow?** F10, Race, **CPU difficulty** goes from Easy to Impossible and counts from the next race. **Very Hard and Impossible** are a little easier now too, because those racers had the extra speed as well. If you want them as hard as before, give them more speed under Advanced there.
- **Fixed: another program could close the game** just by reading what is in its window, as screen readers do ("A native Windows exception (0x8001010D)", Windows).

## 1.3.1 (2 January 2027)

A repair for races of thousands of racers. Races end as they do in 1.3.0.

- **Fixed: the game closed with 10,000 racers when "Smoother picture (frame rate)" was on** (F10, Screen and sound, Advanced). The error window said "Uniform staging overflow". That setting needs every kart drawn on its own, and the memory for a picture has no room for so many. In races of more than 1,000 racers it now pauses by itself, which also makes them faster for everybody who has it on.
- **Fixed: the same with other settings that need more memory**: "Low-detail computer racers" switched off, Miis as computer racers, or split screen, each with thousands of racers. When the memory for a picture is full, the farthest racers are not drawn until there is room again, and the race goes on.
- **Fixed: the game closed while it loaded a race of 3,200 racers or more with "Low-detail computer racers" off** (F10, Screen and sound). That many full models do not fit into the game's memory. With more than 2,000 racers they now always use the simple ones.
- **Copy report now lists your settings**, so that we see sooner what is different on your PC. Your name, folders and addresses stay out of it.
- **Fixed: MKW100's window did not get ready when your saved races were on a drive that is not connected.**

## 1.3.0 (1 January 2027)

Races of more than 12 racers can end differently than in 1.2.1. Races of 12 stay as in the original game.

- **New: one window for installing, playing and updating** (Windows). New here? Download **MKW100-Setup.exe** from the release page and double-click it: it gets MKW100 and opens the window, without PowerShell. Windows warns about the file, because it has no paid signature ([step by step](INSTALL.md#step-2-get-mkw100)). Later, double-click **MKW100.cmd** in your folder. You have 1.2.0 or 1.2.1? Then double-click **Update-MKW100.cmd** once; after that **MKW100.cmd** is in your folder. 1.1.0 or older has no such file: see [Updating by hand](INSTALL.md#updating-by-hand). The window shows what your PC has and what is missing, installs Git, .NET and Python when you press the button, and builds the versions you click: the normal game, Retro Rewind, Item Fever and the others. All of them fit into one folder. A bar shows how far it is. You can stop it while it builds, and the game you have stays as it is. After that the same window has the Play buttons, says when there is a newer version, and can go back to the one before. The `.cmd` files are still there and work as before.
- **New: Copy report.** When something goes wrong, the window says what happened and what to do. One button puts the version, the reason and the end of the log into one text that you can paste into [a report to us](https://github.com/vinichenzo279-wq/mkw100/issues/new/choose). Your user name is not in it.
- **When the game has to close, it says why in plain words** (on Windows), and what helps: the drive was gone, the PC ran out of memory, the graphics card stopped answering, the files of the disc are not there any more, and so on. Until now that window was for programmers only. Back in the MKW100 window there is a note with the button you need: **Copy report**, or **Repair**, which checks your game files and installs the same version again. Your saves stay. Repair is also under **Versions**.
- **The installer finds problems before it builds**, not after: too little free space, a processor that is too old, a .NET that is too old, or the game still running. It says what was found.
- **Moved your WiiCompiled folder?** The installer now says so and asks for the new place. Until now the build stopped with an error that did not help.
- **Updates no longer build the game again when only texts or pictures are new.**
- **Much smoother after the finish, and smoother before the countdown.** In the flight over the course and after the finish, the game prepared every kind of kart again for every picture. Now it keeps them, as it does in the race. On our laptop with 1,024 racers that is 60 FPS instead of 40 after the finish, and 50 instead of 39 in the flight. With 250 racers it is 80 instead of 56, and 61 instead of 51, measured without the game's limit of 60. (Normal game, offline, one player, from 100 racers, not in battles)
- **Ghost Valley 2 and Toad's Factory, the two slowest tracks, run faster with many racers** (by IchNukeDichWeg). Karts near the blocks there, on the belts of the factory and on the bridge of DK Mountain no longer wait for all karts before them. On an M5 Pro with 1,000 racers that is 46% more on Ghost Valley 2 and 75% more in the factory. The races are the same. (Normal game, offline, one player, more than 12 racers, no teams or battles; measured with 1,000)
- **Macs with more fast cores than efficiency cores use more of them for the karts** (by IchNukeDichWeg), such as those with an M1 Pro or M5 Pro. On an M5 Pro with 18 cores the karts ran on 8 of them in races of 256 racers and more, now on 11. There, 2,500 racers run about 3% faster and 5,000 racers about 4%. Macs with a plain M1 to M4 run as before.
- **Fixed: one lightning after another.** Right after the 30 seconds in which the item boxes give none, up to three computer racers could get one each, and used them in a row. Now they have one between them at a time, as in the original game, and none while one lies on the road. The same goes for blue shells, Bloopers and POW Blocks. You still have a chance of your own. (More than 12 racers, offline, with "Every item can lie on the road", which is on by default)
- **Fixed: a Golden Mushroom or blue shell from the road looked squashed in the item window.** It happened when something had hit you while your item slot was spinning.
- **Fixed: computer racers who fell came back burning.** After a fall on Rainbow Road, for example, the fire went on when they were put back, and flames stayed on the road where they had been set down. It now ends when they are put back, as in the original game. The fault was there since 1.0.0.
- **Fixed: "Varied characters, karts and bikes" did nothing past 12 racers when it was switched off** (F10, Racers). Off, each character has one vehicle for the whole series of races, which is faster with many racers: on our laptop about a third with 250, and about a tenth with 1,024. It stays on by default.
- **Fixed: online, nobody from the 13th person of a room on could drive.** They got away at the start, and then their karts stood still for the rest of the race. It was so in every version with rooms that big.
- **Fixed: online, the 13th person of a room and everyone after got no warning of a POW Block**, although it hit them. They see it now as everybody else does.
- **Fixed: online, your own row in the results had your character's name** and not yours, unless you were the host.
- **Fixed: online, the race could come apart after a Blooper** in races of more than 12 racers, when somebody in the room was ahead of whoever used it. Their game slowed down racers that the other games left alone.
- **Fixed: online, after somebody had left a room, the results and the name tags of the next race could show the wrong players' names.**
- **Fixed: online, a Blooper crashed the game in a room of 13 people or more**, as soon as it inked somebody from the 13th on. The splashes on the screen exist only for the first 12 people in the room's list, whatever place they are in. From the 13th on you see the Blooper and your kart turns dark, but the screen stays clear.
- **Fixed: Retro Rewind's knockout races from the menus never got smaller with 12 racers or fewer.** Whoever was knocked out was back in the next race. Bigger fields ran into it as well once they were down to 12.
- **Fixed: in split screen, a Blooper's ink stayed on the screen after you fell and were put back.** It ends there, as in the original game.
- **Fixed: balloon battles of more than 255 racers.** Balloons hung on the wrong racers, points for a hit went to somebody else, and the points of the teams, and so who won, came from a part of the racers only. With 1,024 racers a battle was over at once. A Balloon Battle now has at most 3,072 racers, or 7,168 in a game started for more than 4,096, and a sentence on the screen says so: with more the memory was full and the game closed while it loaded.
- **Fixed: in battles of more than 12 racers the computer drivers went for their own team.** They now go for the other side, each driver for up to six racers of its own, so nobody has a whole team behind them. Lightning and the POW Block spare the right team when a racer from the 13th on uses them (Retro Rewind lets them hit everybody, as before), and the same racers pick their items by their own team's points. In a series of battles the points of everybody past the 12th racer no longer start from 0 each time. Battles of more than 12 racers run differently from 1.2.1 for that reason; battles of 12 are unchanged.
- **Fixed: Item Fever's Boo Mushroom and Boo.** With a Boo Mushroom you drive straight through the others for as long as you are see-through. Until now you looked like a ghost but still bumped into everybody. The Boo did nothing, and whoever used one could not use another in the same race. A Boo lying on the road was also gone as soon as one of the racers past the twelfth drove over it. The Boo works for you and the first 11 computer racers and takes items only from them, whatever place they are in; the Boo Mushroom takes items from the first 64 racers. Also in Retro Rewind with Item Fever's items.
- **Fixed: Item Fever with many racers.** With 255 racers the game could freeze after the finish when a blue shell was still in the air. From about 80 racers on, some items did not work on the later ones: a frozen racer could still steer, and a Giant Banana survived a Bob-omb or a blue shell.
- **Online: Windows and Mac can be in the same room.** Until now every room refused a Mac, because a game built there had no version number to compare. So far the two have not raced each other on two real computers; that is the next test.
- **Fixed: online, the race could come apart between the players.** It happened when the host changed something in F10 (the laps, for example) after starting the game, when one player used automatic drift, when somebody changed a setting in F10 during the race, and after an offline race against Very Hard or Impossible racers. Now everybody has the host's settings as they are at the start, and F10 shows them but does not let you change them until the race is over. Each player chooses their own drift type in F10, Online.
- **Fixed: online, the host's "CPU difficulty" (F10, Race) did nothing.** Computer racers were Hard whatever it said. Now they are as the host has set them.
- **Online, the game says what is going on.** The window's title says when it waits for somebody, and a note on the picture when somebody's game does not answer any more, and when a race is no longer the same for everybody. If the host's game is gone, you wait 15 seconds and not a whole minute. The room shows which of your addresses is for whom, and a host sees when somebody with another version tried to join. It also refuses a player whose My Stuff folder has other courses or karts than the host's, because such a race can't stay the same.
- **Online over Wi-Fi and the internet runs smoother in rooms of up to four people**: a lost packet no longer stops the picture for a moment.
- **Closed one more rare way for the game to freeze in the middle of a race**: two karts that touch two different things on the track at the same moment, such as boulders or mine carts. We found it by reading the code; nobody has reported it.

## 1.2.1 (1 January 2027)

Races of more than 12 racers can end differently than in 1.2.0. Races of 12 stay as in the original game.

- **New: skin against skin.** Each team, and each kind of computer racer, can wear one certain skin from your own Retro Rewind or Character Expansion folder: 500 of one against 500 of another. (F10, Racers, "Choose who the computer racers are" or "Team against team"; or `.\Start-Race.cmd -Racers 1001 -Rivals "500 fk-23 for red, 500 mr-5 for blue"`) The list in F10 shows each skin's head and only what is in your folder. Skins have no team colours, so with them every team has a rim in its colour on the minimap, and the name tags have it as always. Without the folder or the skin the racers have their normal look. No skins come with the game. (Only in the normal game, not in the Retro Rewind version)
- **The start grid uses every road where the track splits.** On Wario's Gold Mine, Grumble Volcano and others everybody lined up on one road, and the other one was empty. Now there are racers on both, so the grid is shorter. Shortcuts that need an item stay empty. On GCN Peach Beach nobody starts where the sea can cover the beach.
- **You start in the place that the counter shows.** Start places and place counter go by the same rule now: nearest to the line is 1st. Until now the counter could show another place than the one you started in, most of all in bends. (More than 12 racers)
- **Fewer racers fall at the start of races of 13 to 255 racers.** Computer racers who started behind a bend drove straight across it and off the road. They follow the road now, as in the bigger races (by IchNukeDichWeg). Nobody starts right in front of a jump any more, and no kart slides off its place on a slope before GO.
- **New: finish times in the results of VS races.** L or R switches the list after a race between names and times, and it stays that way for the next races. On a Wii Remote or Nunchuk it is the minus button. Racers who were still driving when the race ended have an estimated time, as in Grand Prix. (Retro Rewind keeps its own buttons; there your choice now stays for the next race too, except in its KO modes)
- **F10: the Chaos page is three groups now.** Chaos keeps the karts: engine class, gravity, sizes, handling, weight, and what everybody starts with. **Elimination** is new and has everything about who goes out, also Retro Rewind's "Lap KO knockouts per lap" (was in Race, Advanced). **Items** now has item rain, and under "Extra items" lightning, blue shells, Bob-ombs and items for everybody and extra rows of item boxes; "Size of Bullet Bills", "Size of explosions" and "Lightning lasts" are under its Advanced. Your settings stay as they are, and searching for "chaos" still finds all of them.
- **A Golden Mushroom on the road is one long boost when your hands are full**: four seconds, until you are hit, instead of a short one. With an empty item slot you still get to keep it. (Only with F10, Items, "Every item can lie on the road")
- **Battles of more than 12 racers: everybody has a start place of their own.** An arena has six start points for each team, so with 160 racers up to 14 karts stood on one, pushed each other apart during the countdown, and some fell over the edge. Teams still start on their own sides.
- **The window for picking Gecko codes is easier to use.** A `.gct` file holds no names, so its codes showed up as rows like "code at line 185", some of them only half a code. The window now says so, takes the names from the text list of the same codes if you have it, and puts each code together again. Without names you take the file as a whole. New for every list: a search box, "Only codes that work", tick all or none, your own names with a double-click, and the reason next to each code that can't be used. The codes you had ticked stay ticked.
- **Retro Rewind with Item Fever's items is easier to install.** Double-click `Play-RetroRewindItemFever.cmd`: if that version isn't there yet, it asks for your two folders and builds it. The installer asks too if you choose Retro Rewind in its very first run. It says at once if Python is missing or a version doesn't fit, and it works in a new folder as well, where the command from the guide stopped with an error. (Experimental, offline only)
- **A failed installation says why in a file.** `build_failure.txt` in the folder `build-logs` used to name only the step, and the reason was gone with the window. Now it has the reason, the MKW100 version and what was being built, so one file is enough to ask for help. Neither it nor `build_steps.txt` next to it contains the name of your user folder. A step that failed at once could also pass for a finished one on a busy PC.
- **Fixed: races of 600 racers and more went a little differently when every second picture was left out** (F10, Screen and sound; off by default). Which karts bump into each other no longer depends on it.
- **Fixed: "Draw distance of computer racers" did nothing in races of 256 racers and more** (F10, Screen and sound, Advanced; off by default).
- **Fixed: an online race could go out of step as soon as a kart was put back on the road**, when one player had more than 255 racers set in F10 and another did not. Everybody in the room still needs the same version.
- **Fixed: the game could freeze in the middle of a race** when two karts bumped into you at the same moment (found by IchNukeDichWeg), or touched certain things on the track, such as the smoke on Wario's Gold Mine or the boulders on DK Mountain. It was rare, and more likely with more racers and on a busy computer.
- **Fixed: Coin Runners could crash or never end with more than 12 racers.** It always has 12 now, and a sentence on the screen says so. Your racer count stays for all other modes. In a friend room of more than 12 people the round is a Balloon Battle instead.
- **Fixed: Retro Rewind's SW2 Rainbow Road crashed right after GO with more than 12 racers** ("Missing indirect jump target 0x81863032"). That track is one long lap of sections, and Retro Rewind's list of who has passed which part has room for 12 racers. Through the Fire and Flames, in its custom track pack, had the same fault. Its other one-lap tracks, such as Maka Wuhu, do not use that list.
- **Fixed: foreign pictures on the sails of the windmill on Moo Moo Meadows.** The start banner and the trees there, and the trees on Mario Circuit, were drawn twice as well. It happened only with "Low-detail course" switched on (F10, off by default). In older versions, switching that setting off helps.
- **Fixed: the licence showed a "?" for cups that you can already play.** Star, Special, Leaf and Lightning Cup, and 200cc, now show there with the trophies you won, also the ones from before. It happened with "All characters, vehicles and cups available" (F10, on by default); your save stays as it is.
- **Fixed: Retro Rewind's vehicle menu could show the wrong vehicles after a Grand Prix.** After the award ceremony it no longer went by the look you had picked, so the vehicles had other colours, and with Vacation Luigi the driver lay next to the bike. (Only the menu's picture)
- **Fixed: the place counter stopped at 12th** in Retro Rewind's battle without teams.
- **Fixed: most teammates had no coloured rim on the minimap** in team races of more than 255 racers.
- **Fixed: in big races the points in the results took ages to count up**, over a minute with 1,000 racers. It takes at most a second and a quarter now, as with 12.
- **Fixed: recording two races in a row** could leave the first race's video in the format it was written in, instead of an ordinary MP4. The same happened when another program had the video open just then.
- **Fixed: a recorded team race ended without the team averages.** The list went up to 1st place and the video stopped there. It now stays on for the page with the average of every team, about five seconds.
- **Fixed: continuing the same saved race a second time replaced the finished video of the first time.** The second one gets a name of its own now, "... (whole race) (2).mp4".
- **Fixed: after a new install, the first race from Start-Race.cmd or Continue-Race.cmd was already going on** behind the black "Compiling shaders" screen, for more than a minute. It waits until the screen is gone now, and so does the title.
- **Fixed: on a new installation, the very first start with Start-Race.cmd ended in the title screen** instead of the race, because the game makes its save file first. (Found by IchNukeDichWeg)
- **103 more shaders are prepared at the first start**, most of them for the award ceremony. Without them, parts of its scenery and some cups' trophies could show up late the first time.
- **The text while the game prepares its shaders is big enough to read.**
- **Start places come out the same on Windows and Mac** in the biggest races too. (By IchNukeDichWeg)
- **Big races run faster.** On a laptop with a Ryzen 7 PRO 6850U, races of about 1,000 racers went from 41 to 56 steps a second when every racer has their own kart and driver, and from 56 to 72 when they share a few (60 is full speed; three races each). Part of it is by IchNukeDichWeg.
- **Races of 100 to 255 racers run faster when many karts are in view**: at the start of a race with 255 racers, the same laptop went from about 40 to about 90 steps a second. Karts of a kind, and the heads on the minimap, are drawn together there now, as in bigger races. Not online and not with Retro Rewind or Item Fever.
- **Faster on Macs with Apple silicon**: a race step takes about a quarter less time, measured on an M5 Pro with 255, 1,000 and 2,500 racers. (By IchNukeDichWeg)
- **Mac: installing with one command works again**, and INSTALL.md has the steps. The script did not start, and the game it built left out parts of the picture in races of about 255 racers and more. (By IchNukeDichWeg)
- **Linux:** the same two repairs for its build script. Not tested yet.

## 1.2.0 (31 December 2026)

The finished version of the two betas: everything under 1.2.0-beta2 below is in it. Races of more than 12 racers can end differently than in 1.1.0.

### New since 1.2.0-beta2
- **Fixed: a rare crash in the middle of a race**, reported from an Item Fever race with a giant banana. Both betas have this fault, in every mode; 1.1.0 does not.
- **Fixed: in a new install, vehicles and characters were missing** at the start of the first races on each track, until the countdown or longer. The list of shaders that the game prepares when it starts was out of date and was missing from the play folder. There is a new one, from all tracks, arenas and menus. The first start works through it on a black screen with a counter: about 90 seconds on our laptop, three minutes at most. If the game opens before the counter is at 0, some can still be missing in the first race. Use Play-MKW100.cmd for that first start: a race from Start-Race.cmd or Continue-Race.cmd would already run behind that screen.
- **Fixed: the finish music started too early** in races of 256 racers and more when you were further back than 255th place: it came when one certain computer racer finished, not when you did.
- **Fixed: installing or updating could stop with "Access to the path … is denied"** while another program, such as a virus scanner, was looking at the files. It waits up to ten seconds now, and an update then copies the files instead of moving the folder.

## 1.2.0-beta2 (31 December 2026)

**This is a beta**: less tested than a normal version. Keep your 1.1.0 folder and install the beta in a folder of its own. **Update-MKW100.cmd** moves you on to 1.2.0 when it is out.

Built on the newest WiiCompiled. The big speedup for the largest races is by **patchzyy**, who makes WiiCompiled.

Races of more than 12 racers can end differently than in 1.1.0. Races of 12 stay as in the original game.

### New since 1.2.0-beta1
- **Races of up to 255 racers, the most you can have online, now start exactly the same on Windows and Mac.** Larger ones can still differ. (With IchNukeDichWeg)
- **Fixed: the same race could end differently** on several processor cores on tracks with moving floors, such as Rainbow Road, when a racer came back from a fall. (Found and fixed by IchNukeDichWeg)
- **Fixed: races of 256 racers and more on Bowser's Castle could end differently each time**, because of the flame poles. (Found and fixed by IchNukeDichWeg)
- **Fixed: races of 256 racers and more could crash**, more often once the first racers had finished. 1.2.0-beta1 has this fault, 1.1.0 does not.
- **Your racer with the computer driving goes back to the road** when it is stuck twice in the same place. (By IchNukeDichWeg)
- **Fixed: vehicles were missing in the menus** after a race of 256 racers and more: yours in the course menu, and some in the vehicle menu.
- **Fixed: minimap icons beside the road** in races of 256 racers and more, when racers were hit. Hit icons also spin at their normal speed again, and drawing them takes less work.
- **Fixed: standing still did not always put you out**: when others pushed your kart or it rolled down a slope, the time began anew. Without accelerating or braking it goes on now. It counts only while "Falling off puts you out" or "Being hit puts you out" is on.
- **Fixed: "1st place view" and "left" stayed on the screen** for a moment after leaving a race.
- **Minimap icons are mixed again** in the biggest races: the leaders lie on top, as in the game, instead of one character above all others. F10 has the game's own way of drawing them too, which is slower. (F10, Screen and sound, "Minimap drawn the game's own way"; off by default)
- **Knocked out, you hear the race on**: the music no longer stops in the last lap, and a new leader no longer brings the place jingle in its lowest pitch.
- **Fixed: the sounds for a change of place came out slow** in races of 256 racers and more, up to three times as long as normal with every second picture left out. Other short jingles are made the same way and should be right again too.
- **Fixed: the race got quieter after you were knocked out.** A few seconds later the karts and the other sounds dropped by up to half until the end of the race.
- **Every picture is drawn again**: both settings that leave out every second one are off by default. They stay in F10. If you never changed them, they switch off by themselves.
- **The sound no longer stays late after a hitch**: what had piled up is played a little faster until it is gone.
- **With the minimap off**, its icons cost nothing any more in races of 256 racers and more.
- **F10 says plainly when a change needs a restart of the game**, in yellow: next to the racer count, at the setting, and at the bottom of the menu for as long as one is waiting.
- **"Effects of far racers" is gone** from F10: leaving them out made races no faster. Every racer's dust and sparks are drawn again.

### New
- **Races of 256 racers and more are much faster**: in steps of the race a second (60 is full speed), 1,024 racers with a mix of characters and vehicles went from 11.7 to 38.8, with every picture drawn. With fewer kinds of karts 1,024 racers went from 10.7 to about 50 and 504 from 20.8 to 54. Measured on one laptop, on Luigi Circuit; other tracks and PCs differ. Karts of the same kind are drawn together, and the work is spread over more processor cores. (By patchzyy; offline, normal game, one player)
- **Smaller races past 12 racers need less work too**: 255 racers went from 38.7 to 58 steps a second in the same test. Moving floors such as escalators and conveyor belts no longer hold all karts up, a late picture no longer waits for the clock, and models, sounds and effects wait less for memory. (By IchNukeDichWeg)
- **What it leaves out is up to you**: shadows of far racers, the sounds of far karts, names above the racers, and from how many racers on every second picture is drawn. (F10, Screen and sound)
- **Long races on disk**: F6 keeps a race from Start-Race.cmd in a file, and Continue-Race.cmd goes on with it, also after a crash. It can save by itself every few minutes. On a Mac it works only for a race started with options, without these two files. Only the version of the game that saved a race can go on with it. (F10, Recording, "Long races on disk"; off by default)
- **Update-MKW100.cmd** shows what is new, asks, copies your settings and saves, and then downloads and builds the new version. **Previous-Version.cmd** brings back the one you had.
- **My-Mii.cmd** puts your own Mii into the game, from Dolphin or a Wii Mii file.
- **Pick-GeckoCodes.cmd** shows the Gecko codes with a box to tick for each.
- **Plain digits for your place**, in the same spot as the usual numbers. (F10, Screen and sound; off by default)
- **Lap KO in the normal game**: after every lap the last racers go out, until one is left. You choose how many go each lap, or leave it to the game; the race gets the laps to match. Offline Grand Prix and VS, 2 to 10,240 racers, also in split screen. (F10, Chaos, "Lap KO"; off by default. Retro Rewind keeps its own.)
- **"Team against team"**, such as 1000 Marios against 1000 Luigis, is one switch now. (F10, Racers, Teams)
- **Waiting times of lightning, blue shells, POW Blocks and Bloopers**: how many seconds the item boxes give none after GO, and again after one was used. The game's own times are the default. (F10, Items, Advanced, "Item waiting times"; `--item-waits=`)
- **Elimination without blue shells**: with "Being hit puts you out", blue shells can hit without knocking anybody out. (F10, Chaos, "Blue shells spare you"; off by default)
- **Elimination: standing still** for 10 seconds puts you out too, with a countdown. (F10, Chaos, "Standing still puts you out"; on by default)
- **Elimination: the race can end when all players are out**, a few seconds after the last one; the computer racers get the places they have then. In split screen it waits for all of you. (F10, Chaos, "Race ends when all players are out"; off by default)
- **"OUT!" instead of "FINISH!"** on your screen when you are knocked out. A real finish still says "FINISH!".

### Changed
- **Every picture is drawn**, in races of any size. A big race can run slower than normal for it; 30 pictures a second, with the race closer to full speed, is a choice now, always or only when a race slows down. (F10, Screen and sound, Advanced, "Always every second picture" and "Every second picture when a race slows down"; both off by default)
- **Names above the racers** are off in races of 256 racers and more, and only the 12 karts nearest to you, yours included, are heard there. (F10, Screen and sound)
- **A new F10 menu**: eight groups instead of a bar with long lists, the racer count first and biggest, one short line for each setting, and its explanation and FPS cost at the bottom when you point at it. The technical ones are under "Advanced". It shows what you changed, can reset a group, and has a search. It works with mouse, keyboard and gamepad. Your settings stay as they are; `docs/mkw100/f10-menu.md` says where each one is now.
- **Lightning, POW Blocks, Bloopers and blue shells** come out of your item boxes at the game's normal rate again past 12 racers. Computer racers still get them far less often. Offline.
- **Item warnings** past 12 racers: a blue shell goes first, and stars or Mega Mushrooms behind you only show when they are close. (F10, Screen and sound, "Item warnings")
- **Your settings stay after an update**, except where we changed a default: if yours was still the old one, it follows the new one, once. This covers points, crowds, items on the road, item distribution and several CPU cores. You can switch any of them back in F10.
- **Wrong game files**: the installer and the game now say what is wrong with them, what they found and that you need the PAL version.
- **Item rain** drops only a fifth as many stars, Mega Mushrooms and Bullet Bills, and more ordinary items instead. (F10, Chaos, Item rain, "Stars, megas and Bullet Bills"; 100% is as before)

### Fixed
- **Item Fever past 12 racers**: the Ice Flower and the Penguin Suit freeze everybody, the Wand works for and on everybody, a Boo Mushroom steals by driving through others (in Retro Rewind with Item Fever's items at 12 racers too), computer racers pick up rained items, and a thrown Thunder Cloud reaches its target.
- The old position digits no longer flash at the start of a race or when your place changes quickly.
- Your own lightning bolt, and explosions such as those of Moonview Highway's bomb cars, stayed invisible in big races.
- The blue shell's warning beep went silent or stuttered in big races.
- Warnings for stars and Mega Mushrooms behind you mostly stayed hidden past 12 racers.
- Moonview Highway: past 12 racers, a car that has just hit you spares you for a moment again, as in the original game.
- Retro Rewind: a battle without teams and with more than 12 racers no longer crashes after the results.
- Online: you hear the shell warnings for your own racer, not the host's.
- Results list: the D-pad scrolls with Retro Rewind and similar packs too, and keeps scrolling while held.
- Installing no longer stops when a security notice is published for one of the build tools.
- Mac: the packaged app lacked files that the game needs to start.
- Gecko codes: a code with a damaged or missing line is left out completely, with a message that names the line.
- "The computer drives for me" (F9) dodges POW Blocks now, as the game's own computer racers do.
- In big races, racers who start inside an item box could get lightning right at GO. Now the game's 30 seconds without it count for them too.
- When everybody keeps getting Bullet Bills, a racer jammed as a Bullet Bill for 4 seconds is now put back on the track by Lakitu. Before, it could be stuck there for more than a minute.
- Computer racers of one chosen character with "Any vehicle" get all 12 vehicles of their weight, not only the standard kart and the standard bike.
- The sound when your place changes no longer jumps to a much higher note at exactly 255th place.
- The lap counter shows laps above 8, up to 99.
- Elimination: when somebody has driven all laps, they are named the winner, and the race ends once only one is still driving. `--race-end-after-first` waits for a real finish, not for the first knockout.
- After a race started with Start-Race.cmd without a licence, the results show your character's name instead of an empty line.

## 1.1.0 (29 December 2026)

Races of more than 12 racers can end differently than in 1.0.0. Races of 12 stay as in the original game.

### New
- **Every item can lie on the road** and be picked up, also lightning, Mega Mushrooms and Bullet Bills. A Golden Mushroom or blue shell goes into your hand if it is empty. On past 12 racers, offline. (F10, Chaos)
- **Item rain** drops those items too, lightning only rarely. Thunder Clouds only if you switch them on. (F10, Chaos; off by default)
- **Your own item odds**: for you and for computer racers, by place too if you want. (F10, Local VS)
- **Teams with their own character and vehicle**, such as 1,000 Marios against 1,000 Luigis. (F10, Local VS)
- **Elimination** by falls, hits or both: the last one driving wins. (F10, Chaos)
- **Racer count** first in F10, Local VS: type it in or use the quick buttons. The Racers row in the game's rules menu goes in round steps, up to 10,240.
- **More options in F10**: no minimap, a Thunder Cloud that makes you giant, more careful computer racers, everybody a custom character (needs the Character Expansion files). All off by default.
- **Start-Race.cmd**: any character in any vehicle.
- **First place's view** shows the display and plays the sounds of the racer you see.
- **Red notes in F10** say which settings cost FPS.
- **Save states (F5 and F8) on Apple silicon Macs**, by IchNukeDichWeg.
- **A version number**, and these notes.

### Changed
- **Crowds**: karts no longer pass through each other in a jam. From 600 racers on they still do, but only far away from you. (F10, Local VS)
- **Simpler points** past 12 racers. The old choices are still there. (F10, Local VS)
- **Triple shells and bananas** come out of item boxes again in races of about 500 racers and more. (F10, Local VS, "Items out at once")
- Lakitu no longer takes your kart back for standing still while the computer drives it.

### Fixed
- Past 255 racers, boost flames and other effects of some racers showed on others.
- Some start places in big races faced a wall.
- After a race started with Start-Race.cmd the game froze on the way to the next course.

## 1.0.0 (28 December 2026)

The first version with a number: everything up to that day.
- VS races with 1 to 255 racers, and up to 10,240 offline as an experiment.
- Karts on several CPU cores.
- Save states: F5 saves a running race, F8 goes back to it.
- Race recording, race controls (F9) and chaos options (F10).
- Computer racers as Miis, your own Gecko codes, custom tracks and textures in My Stuff.
- Online play (being tested), 8 player split screen, Retro Rewind and Item Fever.
- Insane Kart Wii and Formula Kart Wii are no longer supported.
