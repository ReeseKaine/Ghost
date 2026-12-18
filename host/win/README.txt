GHOST -- an unofficial PC port of Gauntlet 4
=============================================

This folder plays Gauntlet 4 (Sega Mega Drive / Genesis, 1993) from a C++ translation of
the original game code. It is not an emulator running the cartridge: the game's own code
was translated to C++, and only the console hardware around it (video, sound chips,
controllers) is emulated.


1. WHAT YOU NEED
----------------

  ghost.exe      the game
  SDL3.dll        window, sound and gamepad library (keep it next to ghost.exe)
  THIRD_PARTY_LICENSES.txt   licences of the other people's code inside ghost.exe
  a ROM           your own copy of the Gauntlet 4 cartridge (September 1993 version)

Put your ROM in this folder and name it:

  gauntlet4.bin

The launcher (double-click ghost.exe) uses gauntlet4.bin when it is here.

WHAT'S NEW IN 0.2.4:
  NEW MODES AND FEATURES:
  - BATTLE against the computer: 1-3 CPU players fill the empty seats (one person: up to
    3 CPUs; two people: up to 2). They fight everyone, each other too, and each picks a
    random hero. The BATTLE menu's "CPUs:" line sets how many (remembered).
  - Hero choice in BATTLE too: any hero for any player, the same as in Arcade.
  - SHOP goals for Arcade upgrades: CREDITS appear after reaching level 50, OWN CREDITS
    after level 50 with 2+ players, NO HEALTH DRAIN after level 75, ZOOM OUT after 10
    hours of play. INFINITE CREDITS now costs 1B. Items already bought stay.
  - ZOOM is now one setting for Arcade and Quest: buy it once, use it in both.
  - Cheap SHOP starter items. Arcade: SLOWER DRAIN, START POTION, START KEY, HEARTY FOOD.
    GAUNTLET III: CAMP RATIONS, STARTER POUCH.
  - HERO COLOURS in the SHOP: wear your own colour (your hero and your part of the panel).
  - 16-BIT GAUNTLET II WALLS: the Gauntlet II walls (Gauntlet II mazes and GAUNTLET III)
    now look raised, Mega Drive style: lit along their top and left edges, shaded along
    the bottom and right, in their own colours. The pause menu's WALLS line switches
    between 16-BIT and ARCADE (remembered). Graphics packs get the same shading.
  - MAZE EDITOR: while editing, secret walls show a little blue and trap walls a little
    green (a shade per trap group: 1 yellow-green, 2 green, 3 teal), so they stand out.
    Trap floor tiles get their group's shade too, so you can see which walls they open.
    New in the editor's Start menu: NAME (type a name, or pick letters with the d-pad),
    RULES (Gauntlet II's maze rules: shots stun or hurt players, wrap-around, players off
    screen, invisible walls or trap walls, trap walls that come and go, and exits that
    are fake or move around) and DELETE MAZE (asks first).
    Gauntlet IV pieces: the six power potions (extra magic, shot power, shot speed,
    fight power, armor, speed) and weaker monsters (ghosts, grunts, demons, lobbers and
    sorcerers at levels 1, 2 and 3; Gauntlet II's own are level 3).
  - Change the zoom mid-game: once you've bought a zoom level in the shop, a ZOOM line in
    the pause menu (and on CAMP's Options page in Quest) steps it from OFF up to the
    highest level you own. The view changes right away, behind the menu. Not online.
  - EXIT GAME on the SELECT PLAY screen closes the game (it asks first; NO is lit).
  - Session log: each game started from the launcher writes ghost_log.txt next to
    ghost.exe (your settings, what you played, and how it ended -- even a crash). The
    one before is kept as ghost_log_prev.txt. Send it along with a bug report.
  - Smoother Gauntlet II walls in graphics packs: the wall blocks without their own HD
    pictures are enlarged with smooth diagonals and corners instead of stair-steps.
  - Smoother Upscaled pack: Gauntlet IV's own pictures (heroes, monsters, floors, walls)
    are enlarged the same smooth way. An Upscaled pack made by an older version is made
    again by itself the first time you start a game with it (under a second).
  GAMEPLAY:
  - Your own MP3s and the recorded music fade out like the Genesis music: slowly over
    about 2.6 seconds. They also play quieter while the Quest CAMP menu or the Sacred
    Orb question is open, and return to full volume after.
  FIXES:
  - A Gauntlet IV Quest transporter with no other one within 16 steps now does nothing,
    as on the Mega Drive, instead of sending you across the map.
  - Your own MP3 music (and the recorded music) now fades out when the game stops it, for
    example on reaching a tower's top floor, instead of cutting off. When one tune
    replaces another, the old one fades out underneath.
  - With the compact panel or a zoom, monsters, chests and generators at the left and top
    edges no longer vanish while part of them is still in view; they slide off smoothly.
  - With the compact panel or a zoom, leftover pictures of monsters, chests and items no
    longer pile up at the screen edges and pan with the camera later in a floor.
  - BATTLE: Start now pauses even after you are knocked out of the round (before, nobody
    could pause while only CPUs were left standing).
  - BATTLE: after an Arcade or Horde Mode game, Start on the select-player screen did
    nothing, and there was no way back.
  ONLINE:
  - 0.2.4 only plays with 0.2.4 (everyone needs the new ghost.exe). Shop starter items
    and hero colours work online too.

WHAT'S NEW IN 0.2.3:
  NEW MODES AND FEATURES:
  - BATTLE against the computer: with one controller, a CPU player joins as player 2. It
    finds its way out of its start box, uses transporters, dodges shots, picks up food and
    uses magic. The BATTLE menu's 4th line sets it to Easy, Medium or Hard (remembered).
  - HORDE MODE (BATTLE menu): 1-4 players team up against endless monster waves in the 13
    Battle arenas, offline or online. Waves get bigger and faster; monsters only appear
    where the heroes can reach them. The side panel shows the wave number, and your best
    wave is remembered.
  - MAZE EDITOR (SELECT GAME -> MY MAZES): build mazes from Gauntlet II's walls, floors,
    items, monsters, generators and the dragon. Pick pieces from a picture grid in the
    side panel with the d-pad or the mouse; walls and floors have names and colours (e.g.
    "WALLS: PALE BLUE"). TEST PLAY, save, and PLAY MY MAZES in order. Mazes are kept in
    mymazes.txt.
  - Zipped graphics packs: a pack can be one zip file (launcher Tools -> Zip a graphics
    pack). The HD pack shrinks from about 170 MB to about 24 MB.
  SHOP:
  - Battle points: each round won earns 100K against a person, or 25K / 50K / 100K against
    an Easy / Medium / Hard CPU. Winning the whole match adds 250K against a person, or
    50K / 100K / 200K against the CPU. Online too: each player's points go to their own
    computer.
  - Horde points: each cleared wave pays 10K x the wave number. Shop upgrades are switched
    off in Horde Mode.
  - Secret rooms show up in 1 of every 64 mazes and pay 250M shop points. They play as in
    the arcade: never mirrored, 99 seconds, with the timer in each player's panel.
  - Start with your hero's best gear: the legendary weapon, top armour and top shield
    (MJOLLNIR, GRAMME SWORD, LIGHT OF EXCALIBUR ...). Each appears once that hero has held
    it. It works in GAUNTLET III and IV, and in the Ultimate Challenge too.
  - Tower immunities: new NO SLOW (Earth) and NO SLIP (Water). Tower items stay hidden
    until a hero has finished that tower; HEAL RING now needs the Fire Tower.
  - DOUBLE power-ups in Quest (50M): start with a double dose.
  - XP upgrades go up to +100%: +3% per step, priced from 100K to 100M.
  - New prices: START power-up 10M, PERM power-up 20M, UNLOCKED CHESTS 10M, ULT. CHALLENGE
    500M, HEAL RING / NO NO-SHOT / NO NO-MAGIC 30M each, other immunities 15M each, top
    gear 50M each.
  - Every shop item has a description shown under the list.
  - ULT. CHALLENGE stays hidden until you finish that Quest with all four heroes.
  QUEST:
  - New Quest menu: LOAD GAME / NEW GAME / OPTIONS. LOAD GAME opens your saves at once;
    the Enter Password line is gone.
  - Leaving a Quest: entering the Magical Room ends the game back at the Quest menu. CAMP
    -> Exit goes to MODE SELECT.
  - Gauntlet IV's towers remember your progress in saves, so there's no more tower
    password screen.
  - The panel shows your saved name (e.g. TIFFANY) instead of a stray letter.
  - MODE SELECT shows a short description of each mode.
  GAMEPLAY:
  - Diagonal shots: Valkyrie, Wizard and Elf shots slip through gaps where two walls only
    touch at the corners, as in the arcade. The Warrior's don't.
  - Shot range: shots end after 64 squares, so they no longer fly for ever in wrapping
    mazes and stop you firing.
  - Arcade/Record transporters take you to the nearest other transporter, coming out on
    the side you're walking toward.
  - A key is placed near the start when a maze's start area is locked in with no key.
  - Treasure rooms shuffle between their tunes.
  - Your own MP3s for the title, the treasure rooms and the other one-off tunes play once
    instead of looping.
  FIXES:
  - NO NO-SHOT / NO NO-MAGIC now really let you shoot and use potions on those tiles.
  - The Gramme Sword's slow shots: stats from the shop's DOUBLE dose plus top gear went
    past the game's limit and stopped shots moving.
  - Transporters: a hero could freeze on one in Gauntlet and Gauntlet 4 mazes; the
    top-right transporter on Gauntlet IV Quest floor 191 didn't work, zoomed or not.
  - In Gauntlet II maze 116, a hero with more than 32,767 health was treated as dead.
  - Deeper Dungeons level 1 was sometimes a random maze, and the attract demo showed
    Deeper Dungeons after a Deeper Dungeons game.
  - The bottom and right edge walls now show at normal zoom.
  - In the whole-map view, heroes are no longer held together.
  - In graphics packs, a hero standing behind another sprite keeps the player's colour.
  ONLINE:
  - 0.2.3 only plays with 0.2.3 (everyone needs the new ghost.exe). Online now includes
    Horde Mode and Battle points; the Battle CPU and the Maze Editor are offline only.

WHAT'S NEW IN 0.2.2:
  - GAUNTLET III, start to finish: the Vault's Gold Dragon, the Orb chamber, Morack's
    second form, the epilogue and both endings; no tower password screen; 3-digit room
    numbers; transporters show the teleport sparkle and land where the NES game puts
    you; Vault rooms are no longer empty after the other Labyrinths; new shop item
    UNLOCKED CHESTS (Quest -> GAUNTLET III: open chests without keys).
  - Quest -> Options -> GIII Music: the NES Gauntlet tunes in GAUNTLET III's Labyrinths.
  - MUSIC SETS: several soundtracks side by side, each in its own folder inside "music";
    choose one in the launcher (Audio), the pause menu or the Quest CAMP screen (see
    "Your own music").
  - LOAD SAVEGAME: the Quest and Record menus list your saved passwords (hero picture,
    name, date); left twice deletes one. Options and high scores are remembered
    (options.cfg); OPTIONS has Reset High Scores and Restore Default Options.
  - OPTIONS on MODE SELECT now holds the shared settings; each mode keeps its own.
    New: Statistics, the Hero/Monster Test (for graphics packs) and one Sound Test with
    every Gauntlet 4 and Gauntlet II sound, named.
  - Gauntlet II: the real Gauntlet II walls, the hidden potion, more of the arcade's
    voice lines and sound effects (dragon, pickups, doors, robber laughs).
  - Shop: COIN MULTIPLIER (x2 .. x8 health per coin) replaces START HP; the zoom costs
    more.
  - Launcher: everything the old .bat files did is inside it now (Controls: Players on
    this PC, Pads in background; Audio: Sound buffer, Music set; Tools: Online delay, Log
    music tracks, Save tiles for packs, Log frame times, Music to WAV files).
  - Gamepads keep working when the game window is not in front (Controls -> Pads in
    background).
  - Fixes: zoom stays out for every talk box, CAMP, the dragons' deaths and the Orb
    chamber, with no stray letters; the super sorcerer's tint no longer colours the
    monsters around it; after CAMP -> Exit to Menu, Load Savegame shows the list again;
    the merchant no longer opens the save list; HD pack hero and monster pictures;
    secret rooms with two players; music volume 0 can be turned back up in game; a
    full-zoom slowdown in big GAUNTLET III rooms.
  - Online: 0.2.2 only plays with 0.2.2 (everyone needs the new ghost.exe).

WHAT'S NEW IN 0.2.1 (fixes from a long playtest):
  - The map shown is named in small grey letters in the panel's bottom-right corner, e.g.
    "GII 17" (Gauntlet II maze 17; S = secret room, T = treasure room), "DD 52" (Deeper
    Dungeons), "G1 30" (Gauntlet, in the full randomizer), "G4 A12" (Gauntlet 4 Arcade /
    Quest / Battle / Record maze), "GIII 50" (GAUNTLET III).
  - Zoom: acid puddles, stun tiles, locked chests and the dragon show again when zoomed
    out; shots appear in the right place; Gauntlet II mazes show their right and bottom
    walls; generators keep producing when zoomed out (with a safe limit -- a crowded maze
    could crash an online game); the player no longer vanishes in a crowded maze; the
    zoom stays out while talking to the merchant, at CAMP and in pause menus.
  - Much faster when zoomed out (all processor cores are used): the Gauntlet II mazes no
    longer slow down or crackle.
  - Health above 32767 (the shop's 50000 health) no longer switches the zoom off.
  - The title screen, the Tengen intro and the Quest story screens keep their own look
    with the compact panel / widescreen; the pause menu no longer has tiles showing
    through it; moving walls in treasure rooms no longer make the screen flash.
  - Deeper Dungeons: no more garbled floors (some mazes used floor styles Gauntlet 4
    does not have).
  - IT is drawn with Gauntlet II's own picture: run "Build the data files" in the
    launcher once to add it to g2_sprites.bin (an older file shows the old purple orb).
  - A gamepad switched off and on is found again (also on the launcher screen).
  - Online: 0.2.1 only plays with 0.2.1 (everyone needs the new ghost.exe).

COMPACT HD STATUS PANEL (new): in the launcher, Video -> Status panel -> compact HD. The
panel beside the maze is drawn half size in a narrow column, sharp at your window's
resolution (with a graphics pack, its HD letters), and the space it frees shows more of
the maze -- for everyone, no shop purchase needed; a bought zoom or widescreen adds to it.
Online, the host's choice applies to everyone (it changes which monsters are awake).

PLAYER CAMERAS (new): in the launcher, Video -> Player cameras -> one per hero. With two
or more heroes in play, each hero gets a view of their own and the heroes may split up
anywhere in the maze (the whole maze stays awake, so monsters near every hero keep moving).
On one computer the screen splits: two heroes side by side, or one above the other when the
play area is narrower than tall (classic panel, no zoom); three or four heroes in quarters.
Online, each computer shows only its own player's hero, full size. Magic (a potion) only
reaches the monsters in the view of the hero who used it. With one hero left, the shared view returns.
Arcade and Quest (Record mode is for one player); not on boss floors. Online, the host's
choice applies to everyone.
Online version 12: everyone needs this ghost.exe.

GRAPHICS PACKS (new): replacement pictures for the game's graphics, at any resolution.
Choose one in the launcher: Video -> Graphics pack. A pack is a folder inside "packs" next
to ghost.exe, for example packs\MyPack\, with
  pack.txt   three lines:   name = My Pack    author = me    scale = 2
             (scale: how much bigger the pictures are -- 2 = double, 4 = four times)
  tile_XXXXXXXX.png    a background tile: walls, floors, items, doors, the side panel
                       (8 x scale pixels square, e.g. 16x16 at scale 2)
  sprite_XXXXXXXX.png  a sprite tile: heroes, monsters, shots (8 x scale square; a sprite
                       is made of several of these). It may use its whole square, even
                       where the original was see-through.
  g2pic_NN.png         a Gauntlet II picture: 01-10 dragon (asleep, half awake, heads),
                       11-12 and 20-47 the dragon's other sides, 50-59 acid, 60 locked
                       chest, 61 poison, 70-85 force-field posts. Its size = the original
                       size x scale (the dragon is 32x32, acid/chest/poison 24x24, posts 16x16).
                       And the port's own drawn shapes (16x16 unless noted):
                       100 IT, 101 stun tile, 102/103 force-field beam green (across /
                       up-down), 104/105 red, 106/107 switched off, 108 the dragon's
                       fireball (32x32), 110-114 amulets (in the order of the level file's
                       extras 5-9), 115 the EXIT TO 6 square.
                       180-185: the Gauntlet II maze walls (wall styles 0-5), each a
                       sheet of the style's small wall pieces, 128 wide (x scale); in a
                       "colours = palette" pack they hold colour numbers and take each
                       maze's own wall colours. A pack without them gets the game's
                       walls enlarged smoothly (as the Upscaled pack does), in the maze's
                       colours. Save tiles for packs (launcher, Tools) saves the walls you see.
  g2pic_NN_F.png       frame F (0, 1, 2 ...) of picture NN: give frames and the picture is
                       animated, a new frame every "frame_ticks" game frames (a line
                       "frame_ticks = 8" in pack.txt; 8 if left out). Any picture or shape
                       may be animated this way -- e.g. sparkling beams or a flickering
                       fireball. Without frames, g2pic_NN.png is used.
  attract_XXXXXXXX.png a still Gauntlet II attract screen (the title, the credits, the
                       high scores ...), its full size x scale. The XXXXXXXX part is a
                       fingerprint of the screen. Screens that keep changing (the demo
                       game, the colour-cycling logo) cannot be replaced this way.
  The game reuses its tile places for different pictures, so each tile is known by a
  fingerprint of its picture (the XXXXXXXX part). Anything the pack leaves out keeps the
  game's own picture, so a pack can be as small as a new set of floors. Transparent pixels:
  in a tile they show the game's own pixel; in a sprite or a Gauntlet II picture they show
  what is behind it (so a redrawn monster or dragon may have its own outline).
  Colours: a replaced picture keeps the colours you drew, but follows the game when it dims,
  flashes or pulses a colour; a replaced hero takes its player's colour (red/blue/yellow/
  green) on its own colour parts; super sorcerers get their maroon tint.
  Making one: in the launcher, Tools -> Save tiles for packs: on, then Play; every tile, sprite tile and Gauntlet II
  picture shown is saved once into tiles_dump with its correct name (original size, as the
  game draws it), and so is each Gauntlet II attract screen that stays still for half a
  second (leave the game at the title to see them). Copy the ones you want into your pack's folder, redraw them at your scale,
  done. Those saved pictures come from your own ROM: share your own drawings, not them.
  UPSCALED PACK (new): "Build the data files" now also makes packs\upscaled from your
  Gauntlet 4 ROM alone: every picture in the game (heroes, monsters, walls, floors, the font,
  the panel...) enlarged four times with xBR, a pixel-art enlarger that turns staircase
  edges into smooth slopes without blurring. It keeps the game's own colours (levels, players, fades).
  Choose it in the launcher: Video -> Graphics pack -> upscaled. It is one file,
  pictures.bin, made from your ROM: never share or upload it.
  "Palette" packs (a line "colours = palette" in pack.txt): the pictures hold the game's own
  colour numbers instead of colours, so the game colours them as it draws -- level colours,
  player colours, fades and flashes all work. Their tiles are known by the tile's SHAPE, so
  one picture serves every colouring of it.
  XBLA HD PACK (new, experimental): the Xbox 360 Gauntlet (Xbox Live Arcade) redrew every
  arcade Gauntlet picture at four times the size. make_hd_pack.py (in the source project)
  turns your own copy of it plus gauntlet4.bin into a palette pack, packs\xbla_hd: every
  Gauntlet 4 picture that is the arcade's picture (or almost: Tengen's few changed pixels
  stay as they were, enlarged) gets the HD drawing -- the heroes, many monsters, items and
  generators, and the floors and wall pieces of Gauntlet 4's levels (in each level's own
  colours). Gauntlet 4's new pictures (and the Gauntlet II mazes' own floors) stay as they are.
  Anything the XBLA cannot cover comes from the upscaled pack (its pictures.bin is copied
  into packs\xbla_hd), and the text uses the XBLA's own HD letters where Gauntlet 4's match.
  The heroes: every frame of every hero takes the HD drawing of ITS OWN arcade frame (the
  game knows which frame it shows), so the pieces join up -- no more black squares, holes
  or stray pixels -- and they take the player's colour all over. The Valkyrie's and Wizard's
  skin uses the Warrior's and Elf's skin colour. (make_hd_pack.py does this with
  hero_frames.py; packs made before 2026-12-06 need making again.)
  The monsters (ghost, grunt, demon, sorcerer, lobber, Death, thief) get the same per-frame
  pictures (monster_frames.py, 2026-12-07): no more black squares or loose pixels on the
  ghosts and the thief, the grunt's dark hood keeps its outline, the sorcerer's head is
  whole, and Death has its outline all the way round.
  Choose it in the launcher: Video -> Graphics pack -> xbla_hd. It is made from your own
  copies: never share or upload it.

ZIPPED PACKS (new in 0.2.3): a pack can also be one zip file, packs\MyPack.zip, holding
the same files. It works the same and takes far less room on the disk (the XBLA pack: about
170 MB as a folder of 42,719 small files, about 24 MB as one zip). To make one: choose the
pack in Video -> Graphics pack, then Tools -> Zip a graphics pack, Enter (it can take a
minute; the zip is checked before it is kept). Then delete the pack's folder: while the
folder is there, the game uses the folder (the one you draw in). Zips made with other zip
tools work too.

TESTING A PACK: HERO/MONSTER TEST. Choose OPTIONS on the MODE SELECT screen, then
Hero/Monster Test, to see the pictures with the graphics pack you chose. Up/down picks
what to show: the four heroes (in all four player colours), then the ghost, grunt, demon,
sorcerer, lobber, Death and the thief (each at its 3 strength levels, LEVEL 1-3), the
generators and the items. Left/right turns a hero or monster through the 8 facings (for
items: the next page of three), A or C steps through its actions (heroes: WALK, SHOOT,
FIGHT, SPIN; monsters: WALK, FIGHT, and FIRE or THROW where they have them), B or Start
goes back. (SHOOT and FIGHT were the wrong way round before 2026-12-06.)
Generators are shaded by level (new, in play too): level 1 darkest, level 3 at full
brightness. Gauntlet 4 draws all three levels in the same colours. A quick way to
check a custom pack's pictures -- every frame, every facing, every colour -- without
playing a level.

ONLINE FROM INSIDE THE GAME (new): after the title, SELECT PLAY offers LOCAL GAME (the usual
MODE SELECT), ONLINE: HOST GAME or JOIN GAME, and EXIT GAME (asks EXIT GAME? -- NO is lit;
YES closes the program).
  HOST GAME: you are 1P (red). The screen lists who has joined and in which colour; press
    Start when everyone is in (B cancels). Others join you on port 47100: on a home network
    they type the address shown on the HOST GAME screen (ADDRESS:, e.g. 192.168.1.20); over
    the internet they type your public address instead, and your router must pass port 47100
    (TCP) to your computer (see 4a). Windows may ask once whether to allow it: allow.
  JOIN GAME: type the host's address on the keyboard and press Enter (Esc goes back; the last
    address is remembered). Pick your colour with left/right (2P blue, 3P yellow, 4P green).
  When the host starts, every copy restarts once by itself (the window closes and reopens),
  connects, skips the title and lands in MODE SELECT. In the menus only the host's controller
  moves the cursor; everyone plays their own hero in the game.

THE LAUNCHER (new): just double-click ghost.exe. A start-up screen opens:
  Play / Video / Audio / ROM folder (pick the folder with your ROMs -- any file names: they
  are recognised by their fingerprints) / Build the data files / Quit. (Online play is
  started from inside the game: SELECT PLAY -> ONLINE.)
  Video: Resolution (a list of standard sizes), Display (window, fullscreen, or borderless --
  a full-screen window), Aspect ratio (4:3 as on a TV, square pixels, stretch to fill, or
  sharp -- whole-number steps only, every pixel the same size), Graphics pack (see below).
  Audio: Music, Effects and Voice volume (0-10, left/right; music 0 = no music).
"Build the data files" makes what it can from the ROMs found: so far the Gauntlet II
narration, sound effects, pictures, level set, attract screens and colours (from the Gauntlet II zip -- the
level set also needs the Gauntlet 4 ROM -- in a few seconds) and the clean Gauntlet 4 music
(from the Gauntlet 4 ROM; about 5 to 10 minutes in the background -- the screen shows which
track it is on, and Esc stops it). With the original arcade Gauntlet zip (and the Gauntlet 4
ROM) it also makes arcade_colours.txt, the arcade colours for Gauntlet 4's own levels.
With Deeper Dungeons -- the Atari 8-bit disk (.atr) or the Commodore 64 tape (side 2,
.tap) -- next to the ROMs, plus the Gauntlet 4 ROM, it makes gauntlet3_levels.bin, the
DEEPER DUNGEONS level set (see below); side 2 of the Atari Gauntlet disk (.atr) -- or the
Commodore 64 Gauntlet as a cartridge file (.crt, e.g. a one-load conversion) -- adds the
Atari's own mazes. So the Commodore 64 versions alone (tape + cartridge) are enough. The launcher knows the files by what is on them, so their names don't
matter. With both Deeper Dungeons copies the Atari disk is used (all 11 treasure rooms;
the tape has 6, and its mazes 47 and 53 are slightly different).
Everything make_data used to make now comes from the launcher -- no Python needed.
The pause menu has the same three volumes (left/right); both places share them.
Below it shows what it found: the Gauntlet 4 ROM, the arcade Gauntlet and Gauntlet II
zips, and which
data files are ready. Keys: up/down choose, left/right change, Enter (or A on a gamepad)
starts, Esc (or B) quits. Its settings are kept in launcher.cfg in this folder.

ARCADE ZIPS: use a NON-MERGED MAME set. gauntlet.zip (Gauntlet) and gaunt2.zip
(Gauntlet II) must each hold all of their own files. In a merged set, Gauntlet II's files
are packed inside gauntlet.zip instead, and in a split set some shared files are missing
from gaunt2.zip. The zip names themselves don't matter: the launcher knows the files
by what is in them.

MIDWAY ARCADE TREASURES DISCS: instead of the arcade zips you can put a disc image of
your own Midway Arcade Treasures in the ROM folder (an .iso, .gcm or .chd file):
  Gauntlet     Midway Arcade Treasures (GameCube, Xbox or PS2) or Extended Play (PSP)
  Gauntlet II  Midway Arcade Treasures 2 (GameCube, Xbox or PS2)
The launcher rebuilds the arcade ROM files from the disc (they come out exactly the same as
MAME's). Gauntlet II's sound board is not on the disc, but its sounds are, as recordings:
the launcher makes the Gauntlet II narration and sound effects from those instead (they can
sound a little different from the ones made from gaunt2.zip; when both are there, the zip is
used). PS2 discs work as MAME .chd files (made with chdman createcd or createdvd) or as
plain .iso files.
MIDWAY ARCADE ORIGINS (Xbox 360): one disc image (.iso) has both Gauntlet and Gauntlet II,
INCLUDING Gauntlet II's sound board, so the narration and sound effects come out exactly
as from gaunt2.zip. The PS3 version can't be used: its game files are encrypted on the
disc.
MIDWAY'S GREATEST ARCADE HITS VOLUME 2 (Dreamcast, as a .chd file): has Gauntlet (not
Gauntlet II); the files come out exactly the same as MAME's. Arcade's Greatest Hits: The
Atari Collection 2 (PlayStation) can't be used: its Gauntlet is converted, not the arcade
ROMs.

To check you have the right version, compare its fingerprint (any ROM manager or hash tool
shows these). The September 1993 ROM is 1,048,576 bytes with
  CRC32  f9d60510
  SHA-1  d28e22207121f0e2980dd409b4fb24f9fb8967ae
The August 1993 ROM (CRC32 3bf46dce) is not supported.

Everyone who plays online needs this whole folder and their own ROM. The ROMs must be the
same version: the host refuses a player whose ROM is different.


2. PLAYING ON YOUR OWN COMPUTER
-------------------------------

Double-click ghost.exe and choose Play (players 1 and 2). For three or four players on
one computer, first set Controls -> Players on this PC to 4: the game then plugs in the
Sega Team Player adapter (players 1-4).

A console window opens beside the game; it shows messages (gamepads connecting, errors).

Esc or closing the game window quits.


3. CONTROLS
-----------

Keyboard, player 1:
  Arrow keys   move
  Z            A button
  X            B button
  C            C button
  Enter        Start

Keyboard, player 2:
  W A S D      move
  F            A button
  G            B button
  H            C button
  Space        Start

Gamepads (Xbox, PlayStation, Switch Pro and most others):
  D-pad or left stick              move
  X / Square   (left face button)  A button
  A / Cross    (bottom)            B button
  B / Circle   (right)             C button
  Y / Triangle (top)               C button as well
  Start / Options                  Start

Gamepads can be plugged in before or while playing. The first one connected is player 1,
the second player 2, and so on (players 3 and 4 only with Players on this PC = 4, or online). Unplugging one frees
its slot; the next gamepad plugged in takes it. Until a second player exists (a second
gamepad, or the keyboard's player 2 keys used once), the game is told nothing is plugged
into port 2, so player 1 can choose any hero, the Valkyrie included.

The launcher's "Controls" page shows these keys too.

Gamepads keep working when the game window is not in front (for example while you use
another window, or with two copies of the game open). To turn that off, set Controls ->
Pads in background to "off": then gamepads only work while the game window is in front.
The keyboard always needs the game window in front.

If the game seems to run slower than it should, or the sound skips: in the launcher set
Tools -> Log frame times to on, then Play. The game writes frame_log.txt next to it: one
line every 2 seconds with the frame rate (full speed is 59.9) and where the time went.
It is for this one game only; the switch turns itself off again.

SESSION LOG: every game started from the launcher writes ghost_log.txt next to ghost.exe:
the version, date and time, the options, the files it loaded, the levels played, online
messages and any error. It ends with "session ended", or "CRASHED" if the game failed.
The game before that is kept as ghost_log_prev.txt, so starting again does not lose a
crash. When you report a problem, send that file along (it may show your folder names).

In the game: on the level screen press Start to join, then C to begin (the screen shows
"PUSH START" / "PUSH C-BTN"). To play another hero, move the d-pad up/down BEFORE pressing
Start (Quest: on the "Select player." screen); the hero's name above your panel changes.
Every player keeps their own colour. The menus are moved through with the d-pad and Start.
Story text (Quest mode): hold A or B (or Start) to hurry it, C turns the page.


3a. EXTRAS (NOT IN THE ORIGINAL GAME)
-------------------------------------

  Select Game   After choosing Arcade or Record mode, a SELECT GAME screen asks for
                GAUNTLET, GAUNTLET II (the Gauntlet II mazes; needs gauntlet2_levels.bin)
                or DEEPER DUNGEONS (the Atari mazes; needs gauntlet3_levels.bin), each file
                next to ghost.exe -- without either the screen is skipped. Quest mode
                has its own SELECT GAME: GAUNTLET III (see below) or GAUNTLET IV (the
                game's own quest).

  Start Level   Arcade and Record mode Options: Level 1 (normal) or Level 8. With
                8 the game starts on the real level 8 map, every time, with the level-1
                song. (Through the game's own rules level 8 varies: a random map with a
                hidden power-up the first time after switching on, later the level the
                last game ended on.) Change it in each mode's Options screen before
                starting.

  Hero choice   Arcade, Record, Battle and Quest mode (GAUNTLET III and GAUNTLET IV):
                every player can be any hero, and two players can be the same hero. On
                "SELECT PLAYER BY LEVER UP/DOWN" / "Select player." (and before
                joining a game in progress) press up/down to change your hero; the name
                on your panel changes with it. Each player keeps their colour: player 1
                red, 2 blue, 3 yellow, 4 green -- a red Elf, a blue Wizard, and so on.
                Passwords remember the hero: any player can type any hero's password
                and becomes that hero. Battle and Horde Mode too (since 0.2.4).

  Saves         Quest and Record keep your progress on this computer (saves.cfg next to
                ghost.exe): each time the game makes a password for a player at this
                computer, that player's name, hero and password are saved -- one save
                for each name and hero, 10 for each kind (GAUNTLET IV Quest, GAUNTLET
                III Quest, and each Record level set); when a kind is full, its oldest
                save makes room. The QUEST menu is LOAD GAME / NEW GAME / OPTIONS:
                LOAD GAME opens player 1's saves at once (no Start needed); other players
                join with Start and get their own list. NEW GAME is the hero choice and
                a new name. The RECORD menu is LOAD SAVEGAME / ENTER PASSWORD / NEW GAME
                / OPTIONS. Each player's saves are in their own box, with a picture of
                the hero: Up/Down to look through them, A, C or Start to load (the name
                and password are filled in and checked by the game), Left twice to
                delete, B to go back (Quest: you leave; with nobody left, the QUEST menu
                returns) or, in Record, to type a name instead. Online, each player
                loads from their own computer (the others see "PLAYER n IS CHOOSING A
                SAVE").
                GAUNTLET IV towers: a save also keeps what you have cleared on each
                tower floor, so a loaded game no longer asks for a tower password and
                the towers remember your progress. CAMP -> Exit to Menu saves first.
                (Saves made before version 0.2.3 don't have this yet.)

  Options and   The in-game options (Arcade's, Quest's, Record's and the shared OPTIONS)
  high scores   and the high score tables are remembered between sessions (options.cfg
                next to ghost.exe). OPTIONS -> Reset High Scores and Restore Default
                Options put them back to the game's own (press A or C twice). Neither
                touches the SHOP. Online games always use the game's own settings.
                Like the arcade cabinet, Ghost also remembers where Gauntlet II's
                treasure rooms are in their rotation, so the next game goes on to
                the next room instead of starting again at the first.

  Password      Quest mode (GAUNTLET III and GAUNTLET IV), typing a password: tap B to
                take back one letter; hold B (or press B with nothing typed) to drop
                the password -- "Enter password?" comes back with NO lit, so A or C
                starts a new game. B on that question goes back to your name.

  Leaving a     Quest mode: on the name screen, press B with no name typed to leave;
  Quest         when every player has left, the QUEST menu comes back (B there steps
                back further). During a quest, press Start for the CAMP screen and
                Left/Right to its last page, "Options": Up/Down choose, A or C makes
                MUSIC / EFFECTS / VOICE louder and B softer, and A on EXIT TO MENU
                asks ARE YOU SURE? -- A again ends the quest (back to MODE SELECT);
                B, Up or Down keeps playing. The game's own way still works
                too: hold A+B+C and press Start. Walking into the MAGICAL ROOM before
                the quest is won ends the game too (your progress is saved) and
                brings back the QUEST menu.

  Logo          In Arcade and Record mode the logo beside the maze names the game you are
                playing: GAUNTLET for the Gauntlet mazes, GAUNTLET II for the Gauntlet II
                mazes, GAUNTLET for the Deeper Dungeons ones. Quest mode shows GAUNTLET
                III or GAUNTLET 4, Battle mode keeps GAUNTLET 4.

  Pause menu    Press Start during play to pause: a menu appears under the PAUSE box.
                Up/Down choose, Start (or A / C) confirms: RESUME        carry on EXIT TO
                MENU  asks ARE YOU SURE? (NO is lit; pick YES to quit, B goes back), then
                ends the game and goes back (Arcade: title screen, Record/Battle: mode
                select) It uses the game's own unpause and quit. Not in Quest mode, whose
                pause is the CAMP screen (see "Leaving a Quest"). Online, any player can
                steer the menu.
                ZOOM (once a zoom level is bought in the shop; not online): Left/Right
                steps it from OFF up to the highest level owned (FULL = the whole
                map). The view changes at once and is kept for next time.
                In Quest mode the same ZOOM line is on CAMP's Options page (A up, B
                down).
                WALLS (only where Gauntlet II walls are drawn): 16-BIT gives them raised,
                shaded edges; ARCADE shows them flat, as in the arcade. It changes only
                the picture (online players can each choose) and is kept for next time
                (launcher.cfg, walls=).

  Arcade colours
                Floors and walls in the colours of the 1985 arcade game, in full colour
                (beyond the Mega Drive's 512). Switch it in the pause menu (COLOURS:
                MEGA DRIVE / ARCADE) at any time; add  --arcade-colours  to a launcher to
                start with it on. It needs arcade_colours.txt next to ghost.exe, made from
                the arcade ROM set (gauntlet.zip) by arcade_colours.py; without the file
                the menu item does not appear. It changes only the picture, so online
                players can each choose their own.

  GAUNTLET III  (Being built.) The NES Gauntlet's quest for the Sacred Orb, as a Quest
                mode: choose Quest Mode, then GAUNTLET III. Gauntlet 4's Quest Hub
                leads to the five Labyrinths: FOREST, DUNGEON, WATER, COURT and the
                VAULT (in the castle's place). Each Labyrinth plays the NES rooms in
                order (COURT rooms 1-19, FOREST 20-41, DUNGEON 42-62, WATER 63-78,
                VAULT 79-100), with Gauntlet II's rules (acid blobs, super sorcerers,
                stun tiles, traps...), and ends in a Gauntlet IV boss chamber; then
                back to the hub. Needs nes_levels.bin next to ghost.exe: put your NES
                Gauntlet (.nes) in the ROM folder and use "Build the data files".
                The merchant (in his shop on the hub) and Morack have their own lines.
                Each Labyrinth ends in a Gauntlet IV tower top with its own dragon: COURT red
                (Fire chamber), FOREST green (Earth), DUNGEON yellow (Wind), WATER blue, and
                the VAULT's golden dragon in the Castle; the special floor tiles are gone,
                and the stairs in the bottom corners are exits (back to the hub).
                A Labyrinth has no password of its own (Gauntlet IV asks for one as you
                enter a tower): you always start at its first room.
                The VAULT's "?" room (map 95) hides an extra armor potion in a locked chest.
                Transporters work as on the NES: one leads to the nearest other transporter
                on screen; with none in view you come out of the SAME one on its far side
                (or the nearest free side), so a lone transporter in a corridor lets you pass.
                The trip takes a moment (Gauntlet 4's sparkle): hold a direction meanwhile,
                diagonals too, to choose the side you come out on. When two transporters
                are equally near, the direction you hold also picks which one you go to
                (on the NES that was down to luck). You can come out onto
                anything you could walk onto: a trap tile goes off, an item is picked up,
                an exit takes you out. A monster standing there is pushed aside.
                The NES game's power potions give the matching Gauntlet 4 power-up (shot
                power, shot speed, magic, fight power, armor), and its poison is the skull
                flask: as in Gauntlet II, 50 health lost and dizzy for 10-20 seconds (food
                cures it). Shoot it instead and the monsters slow down for 30 seconds. Run "Build the data files" again to update nes_levels.bin.
                Walls are Gauntlet II's own pictures, read from your arcade ROM, in every
                Gauntlet II maze and every GAUNTLET III room (all 16 wall styles; each wall piece
                picked by its neighbours as the arcade does). Floors are Gauntlet II's own everywhere in
                GAUNTLET III (rooms, boss floors and the hub) and the Gauntlet II mazes, with Gauntlet II's wall shadows
                (g2_sprites.bin and gauntlet2_levels.bin: run "Build the data files" again in the
                launcher to update them).
                After 300 seconds in a Labyrinth room every door opens by itself ("ALL DOORS
                ARE NOW OPEN"); locked chests stay shut. Not on boss floors.
                THE VAULT'S END: when the golden dragon dies, stairs open behind it to the
                Orb chamber. Keys and bomb potions are taken there, and the Sacred Orb (a
                yellow jewel) lies in the middle behind a locked door. Alone, you are told
                to claim your destiny and the door opens. With friends, each hero answers
                "Are you here for the Sacred Orb?" -- if anyone says yes, everyone fights
                until one hero is left: a hero who said yes takes the Orb, one who said no
                gets the choice. If all say no, the door simply opens. Walk onto the Orb
                to take it (ENDING 1), or shoot it: it shatters, stairs appear in the
                lower-left corner, and the golden dragon waits on the floor below again.
                Beat it to return to the hub; the merchant's talk then leads to ENDING 2.
                There are no treasure rooms; instead treasure gives 50% more gold. The
                maps keep their NES numbers (so a number is skipped where a treasure
                room was). Each room starts where the NES puts you; rooms with open sides wrap around left
                and right as on the NES; secret walls and chests hold what the NES
                hides in them (some rooms hide their exit that way). In the VAULT, exits
                that would lead back are FAKE EXITs. Gauntlet II's narration and
                sound effects play here too. Not yet: the
                dragons in the boss chambers, the "?" clue rooms, and the texts after
                each Labyrinth.

  Battle Mode music
                Battle mode plays a new tune each round, in a shuffled order: Gauntlet
                4's own (The SPARK) and six tunes from the NES Gauntlet, played on the
                Mega Drive sound chips with Gauntlet 4's instruments. Every tune plays
                once before any plays again. Needs nes_music.bin next to ghost.exe: put
                your NES Gauntlet (.nes) in the ROM folder and use "Build the data
                files". Without it, every round plays The SPARK as before. Online, every
                player needs the same file (the game checks it with the level files).

  Deeper Dungeons
                Arcade and Record mode play the mazes of the Atari 8-bit Gauntlet's
                Deeper Dungeons disk (128 mazes) plus the 20 mazes of the Atari's own
                Gauntlet disk that are not arcade Gauntlet mazes (the rest of that disk
                is the arcade game's): 126 mazes and 22 treasure rooms. Choose DEEPER
                DUNGEONS on the SELECT GAME screen (or --level-set gauntlet3). As on the Atari:
                levels 1-7 are mazes 1-7, then the others in a shuffled order, each one
                turned a random way of four; a treasure room on level 14 and then every
                4 to 7 levels. As on the Atari, a treasure room gives you 20 to 30
                seconds: treasure there scores nothing when you pick it up, but get out
                through an exit in time and each hero scores 100 for every treasure they
                took; run out of time and there is no bonus. Some mazes make shots
                hurt or stun other players (shown at the start). Poisoned food (shown as a
                flask with a skull) works as on the Atari: a hero with power-ups loses one of
                them; a hero without loses a potion (if any) and 100 health. Shooting it
                just destroys it. It plays like Gauntlet
                otherwise: no Gauntlet II extras, Gauntlet 4's music, Gauntlet II's
                narration.
                Colours as on the Atari: each maze has its walls in one colour (grey,
                gold, red, purple, blue, aqua or green). With COLOURS: MEGA DRIVE the
                nearest Gauntlet 4 wall colours are used; with COLOURS: ARCADE the Atari's
                own shades on a black floor. Needs gauntlet3_levels.bin
                next to ghost.exe (launcher: Build the data files). Online, everyone
                needs the same file.

  Options       MODE SELECT has an OPTIONS line for the settings every mode shares:
                BGM, Language, Controller Test, Sound Test, Hero/Monster Test, Screen Test,
                Statistics, Reset High Scores and Restore Default Options.
                Each mode's own Options screen keeps only its own settings: Arcade --
                Credits per Player, Difficulty, Health Per Coin, Reduce Text, Game
                Type, Start Level; Quest -- Ultimate Challenge, GIII Music; Record --
                Start Level.
  GIII Music    Quest -> Options -> GIII Music: Gauntlet 4 (the towers' tunes) or NES.
                With NES, each GAUNTLET III Labyrinth plays an NES Gauntlet tune
                instead: FOREST track 20, WATER 21, COURT 22, DUNGEON 23, VAULT 24.
                Your own MP3s replace them as music\g4_20.mp3 .. g4_24.mp3 (or in a
                music set's folder). Needs nes_music.bin or those MP3s; without
                either, that Labyrinth keeps its Gauntlet 4 tune.
                Battle has no Options screen now.
  Hero/Monster  OPTIONS -> Hero/Monster Test: each hero in the four player colours,
  Test          every monster at its 3 levels, the generators and the items, in all
                8 facings and every action, drawn with your graphics pack (see
                TESTING A PACK).
  Screen Test   OPTIONS -> Screen Test: the arcade Gauntlet II's service-mode screen
                tests. Alpha Test (every letter of the game's font, in both text
                colours), Color Test (16-step grey, red, green and blue bars) and
                Convergence Test (a fine grid; left/right changes its colour: white,
                red, green, blue). A or C: the next test; B or Start: back. Handy for
                setting up a TV or monitor, and for checking a pack's letters.
  Statistics    OPTIONS -> Statistics: the arcade Gauntlet II's service-mode statistics,
                counted on this computer: each player's coins, minutes played with
                0-4 heroes (0 = menus and attract), total games, total coins and the
                average play time per coin. A or C: each player's histogram (coins
                spent by level, in bands of 10 levels); Up: clear statistics (asks
                first); B or Start: back. Kept in statistics.cfg next to ghost.exe.

  Shop          Choose SHOP on the MODE SELECT screen (not online). Record mode earns
                shop points: when a run ends with ABORT on the results screen after
                a level, each player gets the score per coin gained in that sitting
                (1 point of score = 1 shop point). BATTLE rounds and HORDE MODE waves
                pay shop points too (see those entries). In the shop pick your player
                number (the controller you play with), then ARCADE MODE or QUEST MODE,
                then a hero or a group of upgrades. A or C buys, B goes back. Each
                list only shows what you can buy next, and the item under the cursor
                is explained under the list. Upgrades work in Arcade and Quest mode,
                not in Battle or Record:
                  Hero power-ups    "START" (10M): that hero starts with the power-up.
                                    It appears once that hero has found the hidden
                                    potion for it in that mode. Arcade: "PERM" (20M,
                                    after START): the hero keeps it after continuing,
                                    and the thief and poison can't take it. Quest:
                                    "DOUBLE" (50M, after START): the hero starts with a
                                    double dose of it.
                  ARCADE UPGRADES   CREDITS 10 to 20, then INFINITE CREDITS (1B; you
                                    never use up credits); OWN CREDITS (your credits
                                    aren't shared, at least 9); COIN MULTIPLIER x2 to x8
                                    (each coin gives that many times the health: 2000
                                    becomes 4000 ... 16000); NO HEALTH DRAIN (health
                                    stops counting down; damage still hurts). START
                                    nnnnHP bought before is gone: its price came back as
                                    score.
                                    Starter items: SLOWER DRAIN 25% (250K) and 50% (1M):
                                    health counts down slower (hidden once you own NO
                                    HEALTH DRAIN); START POTION x1 to x3 (100K, 250K,
                                    500K) and START KEY x1 to x2 (100K, 250K): each Arcade
                                    game starts with them; HEARTY FOOD +10% (150K) and
                                    +20% (400K): food gives more health.
                                    Goals: some appear only once that player has earned
                                    them (anything already bought stays): CREDITS after
                                    reaching level 50 in Arcade; OWN CREDITS after level
                                    50 in a game of 2 or more players; NO HEALTH DRAIN
                                    after level 75; ZOOM OUT (Arcade and Quest) after 10
                                    hours of play in any mode (the Statistics' play time; it stays
                                    unlocked if you clear the Statistics). MY MAZES
                                    levels don't count.
                  Quest heroes      XP +3% up to +100% experience for that hero.
                  GAUNTLET IV       for each hero, in GAUNTLET IV's Quest: HEAL RING
                                    (always worn: no damage from the Fire tower's tiles
                                    and no health countdown; shown once any hero has
                                    finished the Fire tower), NO NO-SHOT and NO
                                    NO-MAGIC (those tiles do nothing to you), NO
                                    CONFUSE (the Castle's tiles; shown once you have
                                    held the DEFEND ORB). NO SLOW, NO SLIP and NO
                                    STREAM (the Earth, Water and Wind towers' tiles)
                                    are shown once any hero has finished that tower.
                                    Top gear (50M each): once that hero has held its
                                    best weapon, shield or armor (e.g. the Warrior's
                                    MJOLLNIR, BLAST KNUCKLE, DRAUPNIR; the weapon is the
                                    Castle merchant's), every new Quest starts with it
                                    (GAUNTLET III and IV, also in the Ultimate Challenge).
                  GAUNTLET III      UNLOCKED CHESTS (10M): in GAUNTLET III's Quest, locked
                                    chests open without a key, and no key is used.
                                    CAMP RATIONS (200K): each new Quest starts with a
                                    ration, eaten by itself (+100 health) the first time
                                    your health drops below 300. STARTER POUCH (150K):
                                    each new Quest starts with 1 key and 1 magic potion.
                                    (Not after a password or a loaded save. GAUNTLET IV
                                    has keys and potions enough.)
                  HERO COLOURS      (on both the ARCADE MODE and QUEST MODE lists; the same
                                    colours): BLACK, WHITE, PURPLE, ORANGE, PINK, TEAL,
                                    NAVY, 50K each. Your hero, its shots and your part of
                                    the panel (name, SCORE/GOLD, HEALTH and the numbers)
                                    are drawn in it, in every mode; online,
                                    everyone sees it. A new colour is worn at once; pick
                                    another (or DEFAULT) on the ON/OFF page. Dark ones
                                    (BLACK, NAVY) put that text on a white plate (with a
                                    graphics pack: a white outline).
                  ULTIMATE CHALLENGE  GAUNTLET III and IV: offered after finishing that
                                    Quest with all four heroes. Once bought, switch it
                                    on in the Quest's Options ("Locked" until then).
                                    While on: no shop upgrades, health locked to 750
                                    (GAUNTLET III) or 2000 (GAUNTLET IV), no equipment
                                    (except bought top gear) and no experience.
                  ZOOM OUT          One zoom for Arcade and Quest (sold on both upgrade
                                    pages; a step bought on either counts for both):
                                    5% to 75% (6.25M, +250K a step), then SEE ENTIRE MAP
                                    (25M). The play area shows
                                    more of the maze, and everything in that bigger view
                                    is alive: monsters move, shots fly to its edge and
                                    magic reaches all of it. Generators spawn as often
                                    as without zoom. With several players on one
                                    computer the highest zoom of the players in the game
                                    is used; online, the host's. Works with graphics
                                    packs too. In a maze that does not wrap around,
                                    the view stops at the maze's edge.
                  WIDESCREEN        launcher Video page: Widescreen on gives a 16:9
                                    picture whose play area is wider (more maze to the
                                    left and right, all of it alive) -- once a zoom has
                                    been bought; online, the host's setting is used.
                ON/OFF: ARCADE ON/OFF and QUEST ON/OFF (under ARCADE MODE and QUEST
                MODE) list what a player owns. Press a line to switch it ON or OFF.
                Upgrades with levels (credits, starting health, XP, zoom) step through
                OFF, then each level you own up to the highest -- e.g. a smaller zoom.
                Switched-off upgrades stay bought; online, only what is ON is sent.
                Online, your upgrades come with you: each player's are sent when the
                game starts, and everyone's game uses them. The shop is not open while
                online. Points and upgrades are kept in shop.cfg next to ghost.exe
                (delete it to start over).
                The shop's save, shop.cfg, is protected: each player's line carries a
                check value. Change it by hand and that player starts again (the edited
                file is kept as shop.cfg.edited; the SHOP shows RESET for that player).

  Full Randomizer
                Arcade mode only: choose FULL RANDOMIZER on the SELECT GAME screen. It
                mixes the mazes of Gauntlet, Gauntlet II and Deeper Dungeons into one
                game. Levels 1-7 are the first seven mazes of one of the three games,
                picked at random; after that every other maze of all three comes in a
                shuffled order, each one once before any repeats. Treasure rooms come
                as in Deeper Dungeons (the first on level 14, then every 4 to 7 levels)
                and are a random one of Gauntlet II's and Deeper Dungeons' rooms; a
                Gauntlet II secret trick still earns a secret room. Every maze plays by
                its own game's rules: Gauntlet II mazes with their extras and random
                rules, Deeper Dungeons mazes with poisoned food and Atari colours,
                Gauntlet mazes as plain Gauntlet. The logo above the score
                panel shows which game the maze is from. Options -> Start Level 8 skips
                the first seven. Treasure and secret rooms (here, in Gauntlet II and in
                Deeper Dungeons) play Gauntlet 4's Treasure Room music; the next maze
                brings the level tune back. Needs gauntlet2_levels.bin and gauntlet3_levels.bin
                next to ghost.exe.

  CPU opponent  BATTLE offline: 1-3 computer players take the seats after the people's
                (they press Start on the select-player screen after player 1, each with
                a random hero). They shoot their way out of their start boxes, find a
                way to the nearest opponent -- you or another CPU -- (through
                teleporters too), line up their shots, sidestep shots coming at them,
                and drink a potion when low and close. How many: the BATTLE menu's
                "CPUs: 1" line -- choose it to switch 1 / 2 / 3 (no more than the empty
                seats; remembered). A second person should press a button on their
                controller before choosing BATTLE, so the CPUs leave that seat free.
                Difficulty: the 4th line of the BATTLE menu, "CPU: Medium" -- choose it
                to switch Easy / Medium / Hard (remembered next time).
                  Easy    slower to react, rarely dodges, short bursts, needs a near-
                          perfect line, never uses potions.
                  Medium  the first version.
                  Hard    reacts twice as fast, almost always dodges, long bursts,
                          shoots at slight angles, uses potions up close, and goes
                          for food when hurt.
                Shop points (Battle, also online): the last hero standing in a round gets
                100,000 against another player, or 25K / 50K / 100K against the
                Easy / Medium / Hard CPU. Winning the whole match (the highest total
                score after the last round) adds 250,000 against people, or 50K /
                100K / 200K against the Easy / Medium / Hard CPU.
                Online, each player's points go to their own computer's shop.

  Horde Mode    BATTLE menu, 4th line "Horde Mode": everyone teams up against endless
                waves of monsters in one of the Battle arenas (its exits are walled up,
                the start boxes open). Play joins and health work as in Arcade: press
                Start to join, any time. Each wave is bigger: ghosts and grunts first,
                then demons, lobbers and sorcerers, stronger monsters later, and a
                Death every 3rd wave from wave 6. Clearing a wave leaves food (and a
                potion every 3rd wave). Monsters only appear where the heroes can get
                to (never in sealed rooms); ones left out of sight for 10 seconds, or
                cut off, come back into view. A hero who falls stays out; when
                everyone is down the game is over -- no continue. Your best wave is
                remembered. Shop upgrades are switched off here; instead each cleared
                wave pays shop points to every hero still standing: 10,000 x the wave
                (wave 1 10K, wave 5 50K, wave 10 100K ...). The side panel is laid out
                like Battle's, with WAVE n where Battle shows ROUND n, and the
                GAUNTLET 4 logo. Works online too: the host
                picks Horde Mode on the BATTLE menu and everyone plays together; each
                player's shop points go to their own computer's shop.

  My Mazes      Make your own mazes (Arcade mode). On the SELECT GAME screen choose
                MY MAZES, then MAZE EDITOR (or PLAY MY MAZES to play the ones you
                made, in order, as their own level set). Join with a hero as usual;
                the whole maze is then shown, and the panel on the right shows every
                piece you can place, in groups (walls, maze, items, monsters,
                generators), each the size it has on the map. The yellow frame marks
                the chosen piece.
                  Mouse     left button puts the chosen piece (hold it to draw),
                            right button erases (back to floor); click a piece in
                            the panel to choose it
                  D-pad     choose a piece in the panel
                  C         switch the D-pad to a cursor on the maze and back (for
                            playing without a mouse): then A puts the piece (hold A
                            and move to draw a line) and B erases
                  Start     the editor menu: TEST PLAY (play it; Start -> BACK TO
                            EDITOR returns), SAVE, PREV / NEXT / NEW MAZE, the wall
                            and floor look and colour by name (left / right: e.g.
                            BIG BRICK, BUSHES; FLAGSTONES, WOOD GRAIN), SAVE + EXIT
                            NAME: type the maze's name and press Enter (Esc
                            cancels), or with the D-pad: up/down changes the last
                            letter, right adds one, left removes one, A done
                            RULES: up/down choose, A (or left/right) switches it;
                            an x marks the ones that are on. STUN SHOTS / HURT
                            SHOTS (players' shots stun or hurt each other; one or
                            the other), WRAP SIDES / WRAP UP/DN (walk off one edge,
                            come in at the other), OFF SCREEN (players can split
                            up), HIDE WALLS / HIDE TRAPS (all walls, or the trap
                            walls, are invisible -- shown while you edit), CYCLE
                            WALLS (trap walls come and go), EXITS: NORMAL, ONE
                            REAL (one works, the others vanish), FAKES (the others
                            stay but do nothing), MOVING (the exit jumps between
                            the exit places), MOVING+FAKES. The exit rules need
                            two or more exits.
                            DELETE MAZE: removes the maze you are on (NO / YES)
                While you edit, secret walls are tinted a little blue and trap walls
                a little green, a shade per group (TRAP WALL 1 yellow-green, 2 green,
                3 teal), in the panel too, so you can tell them from ordinary walls;
                each TRAP floor tile gets the same shade as the walls it opens;
                in TEST PLAY and in the game they look normal.
                TEST PLAY also shows the whole maze. A dragon you place is always
                there (in the Gauntlet II mazes dragons come from level 12 on).
                Mazes are kept in mymazes.txt next to ghost.exe (up to 100). They
                use Gauntlet II pieces, plus Gauntlet 4's power potions and its
                weaker monsters (level 1 and 2; the plain Gauntlet II ones are
                level 3).

  Sound effects In the Gauntlet II mazes the arcade's own sound effects play for the things
                Gauntlet 4 has no sound for: the dragon's head struck (a new pitch each
                time), a chest opening, a stun tile, acid, becoming IT, the exit moving,
                shooting poison (a loop while the monsters are slowed, and a warning
                just before it ends), a reflected shot, pushing a wall, a lobber
                throwing, "all walls are now exits". They come from g2_sfx.bin, which
                "Build the data files" records from the Gauntlet II zip by running the
                arcade's sound board (YM2151 by ymfm, Aaron Giles, BSD licence). The
                Effects volume sets them.

  Gauntlet II levels
                Arcade and Record mode play the 117 mazes of the 1986 arcade Gauntlet II
                instead of Gauntlet 4's: choose GAUNTLET II on the SELECT GAME screen.
                Online, everyone needs the same file.
                Needs gauntlet2_levels.bin next to ghost.exe, made
                from the Gauntlet II ROM set by import_gauntlet2.py and g2_convert.py.
                Working: destructible walls (shoot them: 3 stages), secret walls (look
                like walls; shoot one to find food or a potion), random walls (appear and
                vanish), cycling walls (three groups take turns to vanish, every 2
                seconds), the mazes' trap rules (some groups start open; in some mazes
                each trap opens a random group), a lone transporter (puts you beside it,
                on the side nearest the exit), wrap-around mazes (walk off one side, come
                back on the other), the "exit to 6" shortcut on level 1, stun tiles
                (freeze you briefly, then vanish), force fields (beams between posts that
                switch on and off and hurt while on), amulets: you pick them up (jewels on
                the floor);
                invulnerability (15 s) and transportability (walk into a wall one block
                thick to come out on the other side, until the level ends) work;
                reflective shots work (shots bounce off walls like the Wizard's, up to
                4 times each, until the level ends) and super shots (each amulet gives
                11 shots that destroy any monster or generator in one hit and fly on
                through -- not Death) and repulsiveness (monsters run from you for
                15-20 seconds) work.
                Acid puddles (green, wander about, cannot be shot) take 60 health and
                stun you briefly when you touch them; the puddle is used up.
                Magic stuns the acid puddles near you (they blink and stop); magic again
                while they are stunned destroys them.
                Poison (a flask with a skull) can turn up from level 3: touching it costs
                50 health and makes you dizzy for 10-20 seconds (like Gauntlet 4's confuse
                tile; eating food cures it at once); shooting it
                slows the monsters for 10 seconds.
                Treasure rooms: as in the arcade, the first comes on level 9, 10 or 11,
                then every 4 to 6 levels (an exit to 6 starts the count again); the
                next level is one of Gauntlet II's
                treasure rooms -- collect what you can and reach the exit within 20-26
                seconds for a bonus of 100 x players x treasures collected.
                IT (purple orb marked IT) hunts the nearest hero; whoever it touches
                becomes IT and every monster then chases that hero until the level ends
                (with several players, touching another hero passes IT on).
                Locked chests: walk into one with a key to open it -- treasure, food,
                a red potion, a Death, or (rarely) a hidden power potion.
                Moveable walls: some walls can be pushed (walk into them; they slide
                a block at a time onto open floor).
                Super sorcerers blink in and out like sorcerers and throw fireballs
                (a slight maroon tint tells them apart).
                The thief (Gauntlet 4's own) comes from level 8 on and goes for the
                richest hero; kill him to get the stolen item back, or it turns up on the
                next level. As in Gauntlet II he keeps coming back, but with more time to
                breathe: 90 seconds after one is gone (the arcade waits 60), the next
                one comes in. He always takes the shortest way to you -- through a
                transporter if that is quicker -- and teleporting does not shake him
                off. Sometimes it is a mugger instead (his own Gauntlet II look, read
                from the Gauntlet II zip, and a quarter slower than the thief): he takes
                100 health rather than an item ("KILL MUGGER TO RECOVER FOOD") -- but
                shoot him and all he drops is a bottle of cider, as in the arcade. The first on a level is a mugger half the time; after a
                theft the next one is always a mugger, after a mugging a thief.
                Each robs only once. After that a thief hits any hero who gets in
                its way (the Wizard hardest, the Valkyrie least, less with extra
                armour), and now and then it laughs at you.
                Neither comes into a treasure room or secret room before level 60.
                The dragon (Gauntlet II's own picture, from g2_sprites.bin next to
                gauntlet2_levels.bin) guards 18 of the mazes from level 12 on. It sleeps
                until someone comes within 4 squares, wakes up and then stays awake: it
                sways its head and breathes fire in one of five patterns, keeps breathing
                while you stand in front of its mouth, and turns towards the nearest hero
                if that side is open. Only shots at its head hurt it, and only while it
                is breathing fire (as in the arcade) -- 10 hits slay it and it leaves
                treasure; each hit makes it switch to another of its five fire
                patterns. Magic stuns it for a few seconds.
                Invisible walls: in mazes 6, 23 and 101 all walls are invisible, and in
                94, 97, 101 and 115 the trap walls are -- they are still there and still
                block you, as in the arcade.
                Random rules: as in the arcade, very long games get harder. From level
                104 some mazes wrap around; from level 201 a maze may also get a random
                rule (player shots stun or hurt other players, fake exits, or players
                can go off screen), shown in a message when the maze starts. "Off
                screen": the camera follows the middle of the group and nobody is held
                at the screen's edge, so heroes can wander out of sight. The pattern repeats every 400 levels.
                Hidden potion: from level 6, and then every 4 levels, a power potion
                is put on a random empty square ("FIND THE HIDDEN POTION"), as in the
                arcade.
                Narration: with g2_speech.bin next to ghost.exe the arcade Gauntlet II
                voice speaks when and as often as the arcade does (traced in its
                program): "Welcome!" and "Red Warrior" (your colour and hero) when you
                join; low-health warnings ("... needs food, badly", "... is about to
                die", "all your powers will be lost"); "that was a heroic effort" after
                surviving a heavy attack; "... now has extra speed" and the other
                powers and amulets; shot food and potions; fake exits ("fooled you!");
                the first-time hint boxes; the maze's rules and level-start taunts; and
                in treasure rooms the countdown from ten (now and then a fake one:
                "just kidding!"). make_data.sh makes the file from your gauntlet2.zip.
                Sound effects: with g2_sfx.bin next to ghost.exe, the Gauntlet II level
                set uses the arcade's own effects where the arcade has one: doors, keys,
                food, treasure and potions, magic, monster and ghost hits, the thief and
                mugger, coins, joining, exits, the low-health heartbeat and hero deaths
                (each player and hero has their own, as in the arcade). A hero's shot
                is now and then the arcade's (each hero has their own), otherwise
                Gauntlet 4's. With the music off (Music volume 0), each maze starts
                with the arcade's short maze-start tune, and a secret room with the
                Gauntlet II title tune, as the arcade does. Gauntlet 4's sounds stay for
                the rest (Death, transporters, traps) and the music.
                Sound test: OPTIONS -> Sound Test is one list of every sound, in five
                groups: GIV VOICES, GIV EFFECTS, GIV MUSIC, GII EFFECTS, GII VOICES
                (the GII groups with g2_sfx.bin / g2_speech.bin). Each sound shows its
                group, number and name. GII numbers are the arcade's own service-mode
                sound test (1-73 effects, 74-213 the voice). Left/right: the next or
                previous sound, up/down: the next or previous group, A or C plays.
                Attract screens: with g2_attract.bin next to ghost.exe, Gauntlet 4's
                attract loop (left alone at the title) is followed by the arcade
                Gauntlet II screens: the title with its colour-cycling logo, the demo
                game, the LEGEND, MONSTERS, the credits and SCORE PER COIN (about 3
                minutes), then Gauntlet 4's title again.
                Music for these screens: music\g2_attract.mp3 (see "Your own music").
                Your own music: make a folder called "music" next to ghost.exe and put
                MP3s in it, recorded yourself from your own copies of the games. Each
                one replaces a piece of music; anything without a file keeps the game's
                own music. Clean recordings also avoid the Mega Drive's habit of
                dropping instruments from the music while sound effects play.
                Music sets: to keep more than one soundtrack, give each its own folder
                inside "music" (for example music\Orchestral\g4_06.mp3 and
                music\Metal\g4_06.mp3), named as below. Choose one with "Music set"
                in the launcher (Audio), SONGS in the pause menu, or SONGS in the
                Quest CAMP screen's Options page (A next, B back). The choices are
                Original (the game's own music), Music folder (MP3s straight in
                "music", if there are any) and each set folder. A song a set lacks
                plays the game's own. A change during play starts the tune that is
                playing again from the new set. The choice is saved in launcher.cfg.
                  g4_XX.mp3        Gauntlet 4's track XX (see the list below). It starts
                                   whenever the game would start that track, so the
                                   game's own order is kept. To see which number plays
                                   where, set Tools -> Log music tracks to on in the
                                   launcher and play: music_log.txt lists every track
                                   the game starts.
                Gauntlet 4's tracks (names from the game's own Sound Test, OPTIONS ->
                Sound Test -> GIV MUSIC, in the same order; "once" = plays once, no loop):
                  g4_00.mp3  Main theme (title screen, once)
                  g4_01.mp3  Treasure Room 1P (once)  \
                  g4_02.mp3  Treasure Room 2P (once)   | the treasure room's timer tune,
                  g4_03.mp3  Treasure Room 3P (once)   | one per number of players
                  g4_04.mp3  Treasure Room 4P (once)  /
                  g4_05.mp3  Back of Beyond
                  g4_06.mp3  Whisper of Phantom     \
                  g4_07.mp3  March in the Dark       | the five level tunes: Arcade mode
                  g4_08.mp3  Sortie                  | picks one at random on level 1
                  g4_09.mp3  Transparent Obstacle    | and lets it play on
                  g4_0A.mp3  Adventures of Iron     /
                  g4_0B.mp3  Fire Starter
                  g4_0C.mp3  Fire Starter (second version)
                  g4_0D.mp3  Retribution
                  g4_0E.mp3  Crux
                  g4_0F.mp3  The Spark
                  g4_10.mp3  Betrayer (short, once)
                  g4_11.mp3  Explosion (once)
                  g4_12.mp3  "..." (short loop)
                  (13 and 14 are "BGM stop" and "BGM fade out": no music.)
                Where 05 and 0B-12 play (Quest mode, the boss, game over, ...) is not
                worked out yet: Log music tracks (launcher, Tools) shows it.
                  g2_level.mp3     Gauntlet II levels: starts on level 1 and plays on.
                  g2_treasure.mp3  Gauntlet II treasure rooms.
                  g2_secret.mp3    Gauntlet II secret rooms.
                                   The music changes only when you enter or leave a
                                   treasure or secret room.
                  g2_attract.mp3   the Gauntlet II attract screens.
                Each MP3 loops, except the tunes the game plays only once (g4_00,
                g4_01 .. g4_04, g4_10, g4_11): those play once, as the game's own do.
                --nomusic turns all music off, MP3s included.
                Clean Gauntlet 4 music without recording anything: in the launcher,
                choose "Build the data files" once (the music takes about 5 minutes,
                no window; the launcher shows how far it is). It plays every
                Gauntlet 4 tune from your own ROM with no sound effects in the way,
                finds where each one loops, and saves them all in g4_music.bin next to
                ghost.exe (about 58 MB). From then on the game plays those recordings
                instead of the Mega Drive music, so no instrument drops out when a
                sound effect plays. Your own g4_XX.mp3 files still come first. Delete
                g4_music.bin to go back to the original sound.
                To listen to the recordings on their own: in the launcher, Tools ->
                Music to WAV files. It writes every track as a WAV file (g4_00.wav, g4_01.wav, ...) into a
                folder called music_wav; open them in any media player. Looping tunes
                play their loop twice, so you can hear the jump back. Start skips to the mode select, as usual. Not shown in
                online games. make_data.sh makes the file from your gauntlet2.zip.
                Mirroring: as in the arcade, every maze is flipped at random each time
                you play it (left-right, top-bottom, both, or not at all).
                Order: Arcade mode follows Gauntlet II's own order -- mazes 1-6, then
                every second maze up to 102, then round again with a growing skip;
                level 6 (and the exit to 6) becomes the maze your last game ended on
                once you have got past level 6. Record mode keeps its random mazes.
                Exits: in some mazes only one exit is real (chosen anew each time) --
                in some the others are fakes that do nothing, and in some the real exit
                jumps to another spot every 5 seconds (it blinks just before).
                Arcade colours work here too, with Gauntlet II's own floor and wall
                colours for every maze.
                Secret tricks and secret rooms: from level 7, about one maze in 64
                hides a "secret trick" (exit while you are IT, save your super shots,
                don't shoot the food, touch acid, fight Death, ...). Do it and the next
                level is one of Gauntlet II's two secret rooms, as the arcade has them:
                find the one exit within 99 seconds (the time left shows in each
                player's part of the panel). Getting out pays 5,000 points and
                250,000,000 shop points, in any mode. With 2+ players, collecting treasure
                raises your score multiplier (and lowers the others').
                (Gauntlet 4's own countdown treasure rooms are off in this mode.)

  Original layouts (built into Gauntlet 4, not an extra): Arcade Options "Game Type"
                switches a few levels between Tengen's versions and the arcade originals.

The extras can all be switched off: add  --original  to the ghost.exe line of a launcher
for the game exactly as on the cartridge. For online play everyone must use the same
setting (the host refuses a player whose setting differs, with the "different ROM" message).


4. PLAYING ONLINE
-----------------

Up to four players, each on their own computer. Each computer runs the whole game, and
only the button presses travel over the internet, so very little data is sent.

One person is the HOST (always player 1, red). The others JOIN and pick their colour
(2P blue, 3P yellow, 4P green). Everyone starts the game the usual way (double-click
ghost.exe, Play), then after the title chooses ONLINE on the SELECT PLAY screen:

  HOST:  choose HOST GAME. The screen shows your address and lists who has joined;
         press Start when everyone is in.

  JOIN:  choose JOIN GAME, type the host's address and press Enter, pick your colour
         with left/right, then wait for the host to start.

When the host starts, every copy restarts once by itself and connects (see ONLINE FROM
INSIDE THE GAME near the top). With 3 or 4 players the Team Player adapter is switched on
automatically.

Your own controls (keyboard player 1 keys, player 2 keys or any gamepad) all control
your player, whichever number you are. The window title shows which player you are.


   4a. Letting your friends reach the host

The joining players must be able to reach the host's computer on TCP port 47100. There
are two ways:

  EASIEST -- a virtual network (no router settings needed)
    Install Tailscale (https://tailscale.com, free for personal use) on every computer and
    sign in to the same network (the host can invite the others). Each computer gets an
    address like 100.x.y.z; the joining players type the HOST's Tailscale address on the
    JOIN GAME screen. ZeroTier works the same way.

  OR -- port forwarding on the host's router
    In the router's settings, forward TCP port 47100 to the host computer's local address
    (shown by running ipconfig in a command prompt, "IPv4 Address", e.g. 192.168.1.23).
    The joining players then type the host's public address (search "what is my IP" on
    the host computer).

  On the same home network, the joining players can type the host's local address
  (the 192.168... one) directly.

The first time you host, Windows Firewall asks whether ghost.exe may use the network.
Allow it (Private networks is enough for Tailscale or a home network; allow Public too
if you use port forwarding and it does not connect).


   4b. Input delay

A button press takes effect a few frames after you press it. That gives time for every
player's presses to reach every computer, so all of the games stay identical. When a game
starts, the host times the connection to every player and picks the delay from the slowest
one: 4 frames (about 1/15 of a second) on a home network, more over the internet. Too short
a delay makes the game slow and the sound crackly, because every computer has to wait for
the others' presses.

You should not need to change it. If online play is jerky, the HOST can set it in the
launcher: Tools -> Online delay (automatic, or 4 to 30 frames; higher = smoother but the
buttons answer later). Only the host's setting counts; it is sent to everyone.


   4c. Online messages (in the console window)

  "net: hosting on port 47100, waiting for N more player(s)"   host is ready
  "net: a player joined (2 of 3)"                              someone connected
  "net: you are player 2 of 3 ... starting"                    the game begins
  "net: refused a player with a different ROM"                 ROM versions differ
  "net: player N disconnected"                                 someone left: the game ends
  "net: DESYNC ... at frame N"                                 the games have stopped
                                                               matching (should not happen:
                                                               please note the frame number)


5. TROUBLESHOOTING
------------------

  The window opens and closes at once
      A message box (and the console window) says why. Usually the ROM was not found: check
      that gauntlet4.bin is in this folder.

  "Wrong Gauntlet 4 version"
      Your ROM is the August 1993 version. Only the September 1993 version works (CRC32
      f9d60510).

  "Unrecognised ROM"
      The ROM is not the plain September 1993 one: it may be patched (for example with the
      SRAM save patch), hacked, or a different game. The program tries it anyway, but it may
      glitch or crash; the unpatched September 1993 ROM is the safe choice.

  "call into untranslated code at XXXXXX"
      The game reached a piece of code that has not been translated to C yet. Note the
      address and what you were doing; it can be added.

  No sound
      The console says "no sound: ..." if Windows offered no sound device. The game still
      runs (paced by a timer instead).

  The joining player cannot connect ("cannot connect to the host")
      Check the address, that the host was already on the HOST GAME screen, the firewall
      question on the host, and the port forwarding / Tailscale setup in 4a.

  Crackling or stuttering sound
      The game keeps about 60 ms of sound queued. On a slow or busy computer, more helps:
      in the launcher, Audio -> Sound buffer: try 120 ms.

  "cannot listen on that port (in use?)"
      Another copy of the game is still hosting. Close it and try again.


6. COMMAND LINE (for the curious)
---------------------------------

  ghost.exe ROM [options]

  --window              play in a window (the launcher uses this)
  --frames N            stop after N frames (0 = never; the default with --window)
  --teamplayer          Sega Team Player on port 1, players 1-4
  --original            no extras (section 3a): the game as on the cartridge
  --arcade-colours      start with the arcade colours on (needs arcade_colours.txt)
  --colours-file FILE   arcade_colours.txt somewhere else
  --nomusic             No music at all, whatever the volume (for testing). Music volume 0
                        is also no music, and turning it up in the pause menu brings it back
  --level-set gauntlet2 Arcade/Record play the Gauntlet II mazes (gauntlet2_levels.bin)
  --g2-levels FILE      gauntlet2_levels.bin somewhere else
  --nosound             no sound (60 Hz timer pacing)
  --wav FILE            record the sound to a .wav file
  --host PORT           host an online game on PORT
  --players N           with --host: total players, 2-4
  --join HOST:PORT      join an online game
  --delay N             with --host: input delay in frames (default: timed)
  --sound-buffer MS     milliseconds of sound queued (default 60)
  --music-log FILE      list every music track the game starts in FILE
  --dump-tiles DIR      save every picture shown into DIR (for graphics packs)
  --shot F,F,...        save those frames as pictures (.ppm)
  --out DIR             folder for the pictures
  --press [P:]BUTTON@F-F   hold a button from frame F to frame F (player P, default 1);
                        buttons: up down left right a b c start
