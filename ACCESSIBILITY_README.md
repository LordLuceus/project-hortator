# Project Hortator — Accessible OpenMW (Beta)

A screen-reader-accessible build of OpenMW, the open-source engine for *The Elder
Scrolls III: Morrowind*. This build adds spoken output, a target scanner,
auto-walk, an accessible HUD, and combat assistance so that blind and
low-vision players can play Morrowind by ear.

This is a **beta**. Things may be rough or incomplete. Please report problems —
see **Reporting problems** at the bottom.

This beta uses the final release of **OpenMW 0.52.0** (upstream revision
`6624b6b935`). See the
[OpenMW 0.52.0 release notes](https://github.com/OpenMW/openmw/releases/tag/openmw-0.52.0)
for engine changes and known issues.

### The other documents in this package

- **`ACCESSIBILITY_KEYS.html`** — every keystroke, including the menus, journal,
  barter, alchemy and spellmaking.
- **`ACCESSIBILITY_AUDIO_CUES.html`** — what each sound the mod plays means.
- **`ACCESSIBILITY_MODDING.html`** — optional. Mods I recommend for this build,
  and where to start with modding. Everything here works without mods.
- **`ACCESSIBILITY_CHANGELOG.html`** — what changed in each release.

---

## Cutscene audio description

The original Morrowind opening cutscene and both Bloodmoon ending cutscenes are
described automatically through your screen reader. The opening description also
includes its written introduction. There is nothing to enable, and narration
does not depend on the setting for reading dialogue subtitles aloud.
Other movies are unchanged unless a mod supplies a description for them.

Descriptions follow the movie's playback clock and use your usual speech rate.
A line is allowed to finish after its timed window, with later lines queued
behind it. The original voices and music keep playing: slower speech can fall
behind or overlap dialogue, so the script may need adjustment for your preferred
rate. **Escape** skips the opening movie and stops its narration. Reaching the
end of the movie also clears unfinished narration before returning to the game.
Minimising the game stops current and queued speech; it is not replayed when
you return, though later descriptions continue with the movie.

English descriptions of the original opening and both Bloodmoon endings are
bundled. Translations,
replacement movies and other cutscenes can use their own description files; see
[Adding or replacing cutscene descriptions](ACCESSIBILITY_MODDING.html#adding-or-replacing-cutscene-descriptions)
in the modding guide, which also explains how to disable a particular description.

---

## What you need

1. **A copy of Morrowind's game data.** You must own Morrowind (Steam, GOG, or
   disc). Project Hortator does **not** include the game itself — only the engine.
2. **A screen reader running.** NVDA is recommended and tested. The build also
   supports SAPI, Windows Narrator (OneCore), and JAWS.

Everything the mod says is also sent to a **braille display** if you use one, on
screen readers that support it (NVDA and JAWS). There is nothing to turn on. This
has been confirmed working on a real display — if you use one and something reads
oddly, please report it.

---

## Installing

1. **Unzip this folder anywhere you have write access** — for example your Desktop
   or Documents. Do **not** put it in "Program Files" or "Program Files (x86)";
   Windows blocks writes there and the game will fail to save settings.

2. **Run `openmw-launcher.exe`.** The first time it runs, it will offer to run the
   Installation Wizard. Let it. The wizard finds your Morrowind data and sets
   everything up automatically. This is the easy path — use it if you can.

3. If the wizard can't find your data, point it at your Morrowind folder (the one
   that contains a "Data Files" folder).

### Manual setup (only if the wizard didn't work)

In the launcher:

- On the **Data Files** tab, tick `Morrowind.esm` (and any expansions:
  `Tribunal.esm`, `Bloodmoon.esm`).
- **Also** open the **Archives** list and tick the `.bsa` files (`Morrowind.bsa`,
  etc.). This step is easy to miss. If the game starts but crashes with a
  `Resource 'meshes/base_anim.nif' not found` error, it means the archives are not
  ticked — come back here and tick them.

### Getting around the launcher

The launcher is an ordinary desktop window, so your screen reader's normal
reading and navigation commands work. A few things are worth knowing:

- It has **four pages** — Data Files, Display, Settings and Import — selected by
  buttons at the top of the window. Tab reaches them, or jump straight there
  with **Ctrl + 1** through **Ctrl + 4**. The Display and Settings pages hold a
  great many game options that are easy to miss otherwise.
- **Tab** moves out of a list to the next control; **arrow keys** move within
  the list.
- On the **Content Files** tab, load order matters, and you can change it with
  the **Move Up** and **Move Down** buttons (just after the list) or with
  **Ctrl + Up** and **Ctrl + Down** while in the list. Each file is announced
  with its position, so you can hear where it landed. Use **Up / Down** to move
  through the list and **Shift + Up / Down** to select several at once; they
  move together and keep their order.
- A **content list** is a named, saved set of mods — which directories, archives
  and content files are enabled and in what order. You can keep several and
  switch between them, which swaps your whole mod setup at once. Files that
  aren't part of the current one are announced as "not in content list".

---

## Playing

Launch the game from the launcher's **Play** button, or run `openmw.exe` directly.

Speech is on by default; you should hear menus and the world announced as you
play. Press **H** in gameplay to open the accessible HUD and confirm speech is
working. If you hear nothing, check that your screen reader or the system speech
output is running, then see **Troubleshooting** below.

Your saved games live in your Documents folder, under `My Games\OpenMW`. Note
that this is the **same** folder a normal OpenMW install uses: saves, settings and
your config file are shared with it, not kept separately. If you already play
OpenMW and want your existing progress left untouched, back up that folder before
running this beta.

**Upgrading from an earlier Hortator beta:** keep a backup of your existing saves
before playing this build. OpenMW 0.52 can read older saves, but saves written
by this build cannot be loaded by pre-0.52 Hortator builds. This includes
quicksaves and autosaves. To go back, you need both the old build and a save made
before the upgrade; restoring only the executable is not enough.

Manual saves, quicksaves and autosaves announce "Saving..." once, including
larger saves that display a progress screen. Fast saves retain their brief
notification after saving finishes.

Tap your view-toggle key (**Tab** by default) to switch between first-person and
third-person views. You hear "First person" or "Third person" when the change
takes effect. This follows your configured controls, not a fixed Tab shortcut.
Holding the key for the temporary camera preview does not announce a switch;
neither does loading a saved game.

### Screenshots (experimental)

> Screenshot framing is experimental: the presets may not choose the most useful
> composition and may change or be replaced. Please tell us which views help and
> which do not. Ordinary screenshots, taken by holding Shift with your screenshot
> key, are not experimental.

Press your screenshot key (**F12** by default) in gameplay to open the capture
menu. Use Up, Down and Enter; **R** repeats the prompt. Press **Escape** or select
**Cancel** to leave without taking a picture. The game simulation pauses during
the menu and capture sequence, then resumes when you return; this does not cancel
an active auto-walk.

- **Current view:** a clean picture in the direction your camera is looking.
- **Selected scanner target:** select a character or object in the scanner first.
  The menu names the selected subject so you can check it before capturing.
  Choose whole-subject framing or a close-up of its upper half. Close-up is
  not face recognition. The camera aims and adjusts its field of view; it does
  not move around the subject, make an NPC face you, or look through walls.
- **Surroundings:** one level view ahead, or four separate views: front, right,
  back and left, relative to your character's facing.
- **Wide landscape:** a level, wider-angle view in your character's facing
  direction. Indoors it photographs the interior, not the landscape outside it.
- **What is blocking me?:** two pictures, one ahead and one aimed at the ground
  near your feet. Your character is not moved or turned to recreate the problem.

These captures omit the HUD and your own body/weapon. Your normal camera mode,
field of view and visibility settings are restored afterwards. An obscured
target is refused; a partially obscured target or nearby obstruction prompts
you before proceeding. These are approximate geometry checks: transparent
surfaces, foliage, effects and darkness can still make a picture unhelpful.
Unusual model bounds may prevent framing. Images cannot diagnose invisible
collision shapes or navigation-mesh faults by themselves.

Success or failure is spoken regardless of the ordinary screenshot-notification
setting. Each capture gets a new dated folder inside **Hortator Captures**, under
your usual OpenMW screenshot folder. It contains descriptively named PNG files and
a short text file identifying the location and, when applicable, your selected
subject. Choose **Open saved pictures** afterwards, or **Open screenshot folder**
in the capture menu, to find them. Failed batches may leave completed pictures
in their folder. Nothing is uploaded; you decide what to share and with whom.

Pictures use your current game-window resolution, not a higher-resolution render.
Framed captures currently require non-stereo rendering. **Shift + F12** (or Shift
with your rebound screenshot key) keeps the ordinary screenshot path, including
its usual overlays. Outside gameplay the screenshot key behaves normally.

---

## Core concepts

**The scanner.** The world around you is grouped into categories (actors, doors,
containers, items, and so on). You pick a category, then cycle through the
objects in it nearest-first. Inside a multi-storey building the list is grouped
by floor — everything on your current level first, then the next nearest level —
so you can sweep one storey before moving on instead of being sent up and down
stairs. (Outdoors it stays plain nearest-first.) The currently selected object
is your *target*.

It starts on the **All** category, which holds everything interactable at once —
actors, doors, containers, items and activators — so walking into a strange room
and pressing Page Down tells you what's there without having to guess which
category to look in first. Narrow to a single category (**Ctrl + 1** … **5**)
when you want a shorter, more specific list.

**The target.** Almost everything you do — facing it, walking to it, activating
it, attacking it — acts on the currently selected target, so you never need to
aim a crosshair you can't see.

**Auto-walk.** Once you have a target, you can have the game walk you to it
automatically, routing around obstacles. Press one of your forward, back, left or
right movement keys to cancel.

**The audio beacon.** A looping directional sound placed on your target so you
can find the way by ear, useful when auto-walk can't reach somewhere and you need
to navigate the last stretch yourself.

**Mods that replace a window.** A few mods rebuild one of the game's own windows
from scratch rather than adding to it. The character sheet is the common case:
Stats Window Extender replaces it, and several other mods (Dignitas among them)
are built on top of that one. Where the original window is replaced, the screen
reader reads the *replacement*, including any extra lines the mod adds, so the
Stats pane keeps working and stays in the Tab cycle. You do not need to
configure anything, and if you use no such mod nothing changes.
Unnamed layout containers are skipped so that their named groups appear
directly in the Stats pane. For example, Enumeratio's counters appear under its
own headings, such as Combat and Magic, rather than internal section IDs.
Named sections and sections with stats of their own keep their grouping.
The health, magicka and fatigue group is called **Vitals**, separate from
Enumeratio's **Stats** counters.
Keyboard navigation starts with your name, then follows the left column from
top to bottom before moving through the right column. Within each column,
sections follow the placement chosen by the extender and its dependent mods.
Attributes and skills with permanent damage are announced as "damaged" in both
the original and replacement character sheets, including their detail readouts.
Temporary Drain and Absorb effects do not trigger that warning.

---

## Key bindings

Menus and dialogs are navigated with the **arrow keys**; **Enter** activates,
**Escape** backs out. **R** repeats a spoken *passage or prompt* — a conversation
line, a journal page, a Yes/No question. It does not repeat the menu row or book
paragraph you are on; for those, arrow off and back on. Out in the world R stays
Morrowind's own "ready / put away magic"; there, **Home** re-announces your
current target. (Home re-reads the target specifically — it is not a general
"repeat the last thing you heard", so it won't bring back a time-of-day readout
or a hazard warning.)

For item transfers, **Enter** asks how many to move when there is a stack, and
**Shift + Enter** moves the whole stack without asking. This works in both
directions with containers and companions, and when buying, selling or returning
items from a barter offer. A single item moves immediately. Equipping and using
items in your normal inventory is unchanged.

The keys below are in addition to OpenMW's normal controls. The accessibility
keys use keys that Morrowind itself leaves free (the number row with Ctrl, Page
Up/Down, the arrow keys with Ctrl, etc.), so they don't clash with movement or
combat.

**This section covers the keys you need for getting around and interacting with
the world.** For the complete list — including every menu, the journal, barter,
alchemy, spellmaking and text editing — open **`ACCESSIBILITY_KEYS.html`**, which
came with this package.

### Scanning and targets

| Key | Action |
| --- | --- |
| **Page Down / Page Up** | Cycle to the next / previous target in the current category. Hold to run through a long list |
| **Ctrl + Page Down / Page Up** | Switch to the next / previous category |
| **Shift + Page Down / Page Up** | Cycle the subcategory filter (e.g. Plants / Storage within Containers) |
| **Ctrl + 0 … 9** | Jump straight to a category: 0 All, 1 Actors, 2 Doors, 3 Containers, 4 Items, 5 Activators, 6 Detected, 7 Waypoints, 8 Locations, 9 Terrain |
| **Home** | Announce current target |
| **Backspace** | Jump back to the first (nearest) target in the category |
| **End** | Clear the current selection |
| **/** (slash) | Search: filter the current category by name, a door's destination, or any note you've attached with Ctrl + K |
| **Ctrl + /** | Clear an active search filter |
| **Ctrl + Up** | Direction filter: show only things lying the way you're facing. Affects every category at once and follows you as you turn; press again to switch off. Handy when an NPC says something is "to the north" |

Detected, Waypoints, Locations and Terrain only appear while they have something
in them, so cycling with Ctrl + Page Down skips them when they are empty. Their
Ctrl + number keys always work and will say "0 in range", so use those to check
rather than assuming a category has gone missing.

### Acting on the target

| Key | Action |
| --- | --- |
| **Enter** | Face the target (turn to look directly at it) |
| **Shift + Enter** | Auto-walk to the target. At a crossing warning, press again to accept, Home for details or Escape to cancel |
| **Alt + Shift + Enter** | Ask for one nearby drop, jump across a gap or walk over damaging ground toward the selected target. Listen for where you'll stop |
| **Ctrl + Enter** | Toggle the audio beacon on the target |
| **Ctrl + Shift + Enter** | Teleport to the target — a last resort for somewhere auto-walk genuinely can't reach. Warns before it acts, and is unavailable during character creation (see **When auto-walk can't get there** below) |
| **Space** | Activate the target (open, take, talk, etc.) — falls back to normal Activate if nothing is selected |
| **X** | Toggle combat / interaction lock-on to the target (keeps you aimed at it) |
| **Shift + X** | Engage: jump to the nearest hostile and lock onto it in one press |
| **K** | Mark / unmark the target as "already looked at" (it reads back as "marked"). Handy for keeping track when looting a room full of identical crates. Marks are permanent: they persist when you leave and return, and survive saving and reloading. Each save keeps its own marks (stored in a small companion file beside the save). Press K again on an object to unmark it. Marks also survive installing, removing or reordering mods; if you uninstall the mod an object came from, its mark is dropped, since the object itself is gone (see **Marks and your mod list** below) |
| **Ctrl + K** | Attach or edit a note on the target — a label of your own that reads back with it (e.g. naming a silt-strider caravaner). Notes are searchable with **/**, so labelling someone "silt strider" lets you find them by typing "silt". Marks the object if it wasn't already |
| **Shift + K** | Cycle the marked-object view: show all objects (the default), then unmarked only (hides what you've checked, so you cycle only what's left), then marked only (focus on just the objects you've flagged), then back to all |

A mark belongs to the **object**, not to the list you set it from. Mark a door
while browsing All and it reads as marked under Doors as well, and a note you
attach from either list is searchable from both.

Taking an item keeps your place in the list, so clearing a container is a matter
of pressing Space repeatedly rather than being thrown back to the top each time.

### Information and orientation

| Key | Action |
| --- | --- |
| **I** | Inspect the selected object's hidden state — says whether a one-shot mechanism has "Already used" or is "Not used yet", then reads out its script variables (e.g. whether a puzzle lever is "on" or "off"). Says "has no readable state" for objects with nothing to report |
| **Alt + H** | Read your health |
| **Alt + M** | Read your magicka |
| **Alt + F** | Read your fatigue |
| **Shift + Alt + H** | Read the current target's health |
| **L** | Announce your location (cell name) |
| **Ctrl + L** | Announce which way you're facing (compass point) |
| **Shift + L** | Announce your height above the ground, or depth underwater |
| **Alt + L** | Announce the time of day and date |
| **Ctrl + Left / Right** | Snap your facing to the previous / next compass point |
| **Ctrl + Down** | Turn around 180 degrees |
| **Ctrl + Up** | Direction filter: narrow the scanner to only what lies the way you're facing (see Scanning and targets) |
| **Shift + Up / Down** | Aim your view up / down a step. Cycles five fixed stops — straight up, up, level, down, straight down — and says where you're aimed. Use it to fly up or down with Levitation, or to surface / dive while swimming |
| **Shift + Home** | Snap your view back to level (horizontal) |
| **N** | Drop a named map note (waypoint) at your current position |

### The accessible HUD

| Key | Action |
| --- | --- |
| **H** | Open / close the accessible HUD (pauses the world) |
| **Up / Down** | Move through the list of stats / status |
| **Enter** | On the active-effects row, drill into the list of individual effects |
| **Left** | Back out of the effects sub-list |
| **Escape** | Back out of the effects sub-list, or close the HUD from the top level |
| **Home** | Re-read the current row |

While the HUD is open, the scanner and quick-info keys keep working, so you can
still cycle targets, check health, and so on. The two exceptions are the keys the
HUD uses itself: plain **Enter** and plain **Home** act on the HUD rather than the
target. Modified combinations still reach the scanner, so Shift + Enter to
auto-walk, Ctrl + Enter for the beacon, and Ctrl + Shift + Enter to teleport all
work as usual.

### The console

Open the console with the default `` ` `` or `~` key. Typing and output are spoken.
The console takes the keyboard for as long as it is open, even if another window
is already up; the window underneath goes quiet and puts you back where you were
when you close the console again. That matters because the console is the only
way out of a few situations the game can't otherwise recover from — see
**Getting unstuck with the console** under Troubleshooting.

| Key | Action |
| --- | --- |
| **Up / Down** | Recall previous commands |
| **Ctrl + Up / Down** | Re-hear previous output, line by line |
| **Ctrl + T** | Make the scanner's selected object the console target (the keyboard replacement for clicking an object). Press with nothing selected to clear the target |

The target is announced as its name followed by its record id — "Arvesa Nadram,
OR_Vess" — because the id is what commands actually act on, and it is what the
console's own title bar shows. Objects with no name are announced by id alone.

---

## Terrain: hazards, shafts and roads

Some things that matter are features of the landscape itself rather than objects
in it — a lava pool, the open shaft that is the only way between floors of a
Telvanni tower, or the road an NPC just told you to follow. These live in the
scanner's **Terrain** category (**Ctrl + 9**), with subcategories **All**,
**Hazards**, **Shafts** and **Roads and foyadas** you can move between using the usual
subcategory keys.

Putting them in the scanner means they behave like every other target: cycle
through them nearest first, hear what each one is with its distance and bearing,
face one, put the audio beacon on it, or **auto-walk to it**. That last one
matters for shafts in particular — walking into the shaft is now just
auto-walking to the selected entry, the same keystroke you'd use to walk to a
door, and it puts you in the column ready to levitate up or down.

The category is skipped when you cycle past it in a room that has neither, so it
only shows up where there is something to report.

### Damaging terrain

Some places try to kill you just for standing in them. Lava is the worst offender
— it deals heavy damage every second, so a wrong step in a Dwemer ruin can end a
character in a few seconds, and it burns your followers too. A sighted player
simply sees the glowing pool and walks around it.

Two things now give you the same information.

**You are warned as you approach.** Walk within about four metres of damaging
terrain and you'll hear what it is and where, for example *"Lava, 3.4 metres
north."* You get one warning per pool as you come near it rather than a
repeating alarm, and you'll be warned again if you leave and come back. Terrain
more than a storey above or below you is ignored, so a lava cave under a walkway
won't nag you while you cross it.

**You can find it with the scanner**, under Terrain's **Hazards** subcategory,
as described above. Where a room holds several, they're lettered — "Lava A",
"Lava B" — so you can tell which one is being announced as you cycle.

A few details worth knowing:

- **Large pools are announced as one thing.** A big lava lake is built out of
  many separate pieces in the game data; they're merged and reported by their
  nearest edge, which is the part that can actually burn you.
- **It works in mods, not just the original game.** Nothing here looks for
  "lava" by name. It looks for terrain whose script does damage to whoever
  stands on or touches it, which is how the game itself makes lava dangerous.
  Any mod's acid pit, fire trap or poison pool is picked up the same way,
  including in Tamriel Rebuilt and other landmass mods.
- **Decorative lava is correctly ignored.** Lava-textured rock and cave walls
  are scenery and can't hurt you, so they are not announced. In one vanilla cave
  only 8 of its 136 lava-named objects are actually dangerous.
- **Unnamed hazards get a sensible name.** Most damaging terrain has no name in
  the game data at all. Where the substance can be recognised you'll hear
  "Lava", "Acid", "Fire" and so on; where it can't, you'll hear "Hazard" rather
  than a meaningless internal id.

Terrain warnings leave you in control. Auto-walk can still take you into
damaging terrain. If you lose about ten health points in a burst outside
combat, it stops and returns you to recent safe ground if it has recorded
any. You'll hear *“Path crosses a hazard. Auto-walk returned you to safe
ground.”* If you enter damaging water from land, the check continues while
you surface, swim to shore and climb out. It can't undo damage already taken.

### Roads and foyadas (experimental)

Terrain's **Roads and foyadas** subcategory lists routes to named places, rather than
anonymous stretches of paving. Each entry tells you its destination, the compass
direction to that destination's approach, and approximate route length,
then separately where to join the road. These two directions can differ when
the road bends. Routes are ordered by
distance. Your current named area is excluded, and districts named after it
(such as "Bal Foyen, Docks") count as the same place. **Undiscovered destination
names are included**, so this can reveal places you have not visited.

Press **Shift + Enter** or **Space** to join and follow the selected route.
Both keys do the same thing; there is no compass-direction question. **Enter**
faces the road entrance, and **Ctrl + Enter** puts the beacon on that entrance,
not on the distant destination. Ordinary non-road targets keep their existing
controls. No configuration or separate mod-specific setup is needed.

The route is planned before you select it. Turns and junctions follow that
plan instead of whichever branch happens to be straightest. If the centre
of a road tile is blocked, auto-walk looks for a connected spot nearby
where you can join or continue along the road.
Roughly every 150 metres you hear the destination and distance travelled.
Your movement keys cancel, including between route sections. Starting another
walk or engaging lock-on also stops the old route.

Routes can also follow recognized dry volcanic channels, so a journey such as
**Balmora to Ghostgate through Foyada Mamaea** need not end where the painted
road does. These entries say **"via foyada"** and can combine roads and channels.
You can select a destination while already in the channel, using the same keys.
The planner checks terrain steepness against the game's walking limit instead
of treating all ash or volcanic rock as a road. Ordinary painted-road links
keep their existing rules.

The game does not attach foyada names to these terrain records, so the scanner
names the **destination**, not the particular foyada. This is terrain-based
recognition, not a hand-drawn catalogue of every named ravine. Mods reusing the
recognized dry-channel materials are supported; different materials may be missed.

Arrival means reaching the **approach to the named area**, not its town
centre or a particular building. A failed section stops the walk rather than
being announced as the road ending or as a successful arrival.

> **Road and foyada routes remain experimental.** This replaces the earlier compass-based
> follower after real play exposed its limitations. The design and coverage may
> change again; feedback on useful journeys and failed approaches is welcome.
> Terrain's **Hazards** and **Shafts** features are unchanged and are not part
> of this experiment.

The planner reads the installed game's road textures, including appropriately
named textures from mods, and recognized dry-channel terrain. It requires a
connected route into a named outdoor area. **Neither painted roads nor terrain
checks prove a clear walking path.** Buildings, rocks and damaging lava objects
are not described by ground textures alone; the walking checks still apply, and
a proposed foyada route may stop rather than get past an obstruction. Bridges,
gaps in recognized terrain, differently named textures and approaches ending outside
the named area can leave real journeys missing. The planner does not invent
connections across unknown ground. Obstacles and the usual auto-walk limits
can still stop a listed route. No route listed does not mean no road or foyada exists.
Anonymous or local-only road patches are no longer separate scanner entries;
roads inside buildings and decorative Daedric paving are not included.

---

## Auto-walk in depth

Auto-walk steers you to your selected target and opens ordinary closed
doors along the way. If you have the right key, it uses it when you get
within reach. It leaves trapped doors for you to handle, even if you
have the key. On long cross-country walks it can warn you about steep
drops or deep water up ahead. Some hazards are hard to detect, especially
on unfamiliar terrain.

Indoors, auto-walk checks for locked or trapped doors and gaps too narrow
to steer through. It looks for another way through before telling you what
blocks the route. For a blocking door, listen for its name, distance,
compass direction and height. For a lock, you’ll also hear the lock level
and whether you have the required key or the lock has no key.

When the door is visible under your scanner filters, auto-walk selects
that exact door in **Doors** and tells you. Press **Shift + Enter** to
walk up to it. When a door is your destination, auto-walk leaves it
closed. You can unlock or disarm it yourself, then select your original
target again.

Map notes and **Locations** give auto-walk a spot on the map. It looks for
a walkable approach there, even when the ground is higher or lower than
your starting point.

**Mark** and **Back** remember the height of the saved spot. If you're
directly above or below it, auto-walk looks for a route to the right
floor. It can finish beside the saved spot on that floor. For people and
objects, it checks that you can reach them before announcing arrival.
If a wall or hillside blocks the way to a door, auto-walk can also
look for a place to use the door from the other side.

A door above you can sound close and still take a long walk to reach.
Outdoors, auto-walk checks for paths that lead away from the door or
downhill first, then wind back up to it. It checks the ground between
sections of a path that the map shows as separate. A detour can take
you past enemies. Press a movement key to stop if you need to fight
or turn back. If the way up goes through a building, you still need
to choose the doors along the way.

On stairs and ramps, auto-walk follows the turns between floors. If a
raised step catches your feet, it checks the landing before trying a short
hop. If it backs up for a running jump, it lines up first and holds its
heading through the landing. It stops if there isn't room to land and
continue safely. It steers around open door panels and looks for room to step clear
of swinging doors. If someone blocks a narrow gap and a sidestep won't
get you past, auto-walk tells you who's in the way and tries to slip by.

On the way to a land target, auto-walk looks for a route over supported
ground, including docks and bridges. It checks the depth between
turns. If the next steps would take you into deep water, it can brake
and check the route again. If it still can't get past on foot, it
may offer a swim or stop before entering the water.

If you're already swimming, it tries to surface and reach a nearby bank
or ramp. Once you get a foothold, it can finish wading up the ramp
before checking the rest of the walk. If you start a walk too far
from a nearby exit, it can offer a longer swim
to a bank on the way to your target. If you're at the surface and the map
is still loading, it can wait up to eight seconds for a way out to appear.
It skips the wait during combat or a timed movement effect. Press **Shift + Enter** again to accept a swim.
If it can't find a way ashore or stops making progress, it gives you
back control **while you're still in the water**. You can still select an
underwater target for a swim.

### When auto-walk offers a crossing

**Shift + Enter** looks for a walking route first. If you need to
cross a gap, descend a ledge, swim or cross damaging ground, the game
can pause and tell you what to expect. **You can accept even when
auto-walk expects you to die.** A first warning can include the combined
cost of several falls or the risk of a later dive.

- Press **Home** for distances, your health, likely damage, spell
  durations and what could go wrong. Press it again to repeat. The
  game stays paused and your spells keep their remaining time.
- Press **Shift + Enter** again to accept this crossing. Holding the
  keys down won't confirm it. Each later crossing needs a new decision.
- Press **Escape** to cancel and stay where you are. You can prepare a
  spell, take a different route or turn back.

**Alt + Shift + Enter** asks for one nearby drop, jump across a gap
or walk over damaging ground toward your target. You can ask even
when a walk around it is possible. Use **Left Alt** if your right
Alt key also sends Ctrl. Release Alt before pressing **Shift + Enter**
to confirm. To try the walking route, cancel and press **Shift + Enter**.

If you hear “This crossing only” or “This jump only,” auto-walk stops
after the crossing. If Water Walking ends during a one-way drop,
auto-walk still stops at the water landing, even if you have to
confirm the swim again.
You may be unable to reach the target or get back up. Listen for where
you'll stop. In water, you must find your own way ashore. On damaging
ground, you may keep losing health until you move clear. You can also
hear this offer on an ordinary walk if auto-walk can verify a jump
across a gap or a drop toward a lower target but finds no way onward.

Auto-walk still needs room to move. A wall, an obstructed dive or a
landing it can't verify can block the attempt. During an accepted
crossing, a movement key gives you control. Stopping auto-walk won't
stop a fall. The game applies damage, drowning and death as usual.
Auto-walk still tries to catch accidental falls and surface if you
slip into water on the approach.

### Detours and stops

A route up a hill or around a wall can start out heading away from
your target. Auto-walk can check for a way round from the far end
and follow the detour even while the distance to the target increases.

If a new outdoor walk needs more map data while you're standing on
land, you may hear “Game paused while the map loads.” Your spells
keep their remaining time. Press **Escape** to cancel. Otherwise,
auto-walk starts as soon as the route is ready or tells you why
it can't continue. This can take 20 to 30 seconds, sometimes
longer on a slow load.

If you hear “Checking for a detour while the map loads,” the game
is still running. Once the area under you has loaded, auto-walk
skips these unpaused waits during combat or a timed movement effect
such as Slowfall. If a search falls short while nearby terrain is
still loading, you can try again once it has loaded.

For a long detour to an outdoor door or object, listen for the
distance along the route. When the walk to the start of a drop or
swim is itself a long detour, the warning gives that distance first.
A long run can drain your fatigue. If you're hit in combat on foot and
have half your health or less, auto-walk can pause once on a long detour.
On a shorter walk to an outdoor door or object, it can also pause
if you're pinned in place or trying to get round an obstruction.

- **Home** gives your health, target and distance left to walk.
- **Escape** stops the walk and lets you take over.
- **Shift + Enter** continues without another combat pause on this
  walk. Enemies can still kill you.

The pause doesn't cover every attack. In particular, auto-walk
won't interrupt a jump or swim for it. A movement key still stops
auto-walk at any time.

If the character gets stuck, auto-walk can try a sidestep or a detour
on foot. If the same turn blocks you twice, it can look for a way to
rejoin the path beyond the turn. On a slope, it can take a wider turn
if you slide back to the same spot. If you slip to one side it can
step back onto the path where it finds solid footing. After a running
sidestep or a failed attempt to walk round the turn, it checks again
from your new position.

If a person or creature is in the way, auto-walk can check for
space to walk around them. If you hear “Trying to move past” and a
name, auto-walk is trying to let you through a crowded spot. At a
tight turn it can back up if there is room to return safely. It can
also check for a new route if more of the map has loaded. If that
route is longer, auto-walk measures progress along the new path.

If detours keep bringing you back to the same spot, auto-walk stops
and tells you. Repeated attempts won't trigger a sideways jump. It
can still hop onto a step after checking the height and landing. If
it can't verify the jump, it tells you and stops. If you get stuck on
the way to a crossing, over water or during a dive, auto-walk tells
you which part it couldn't finish.

If you hear that auto-walk reached its search limit, it couldn't verify a
route in the area it checked. You may hear which part it was checking,
such as a way up, a way down or a way out of the water. For an
underwater target, it can tell you whether it was still checking
the swim or had reached the dive.
A way through may still exist. When every blocked step failed the same
check, you may hear that there was too little room, too steep a slope or
no firm ground for the next step. You may also hear a specific reason,
such as a locked door or an underwater opening too small to swim through.

On a steep hillside, auto-walk checks the ground beside a possible
path. It can take a wider turn when both sides slope too steeply
to stand on.

### Approaching a crossing

If the bank near your destination is too steep, auto-walk can check for
another place to get out and walk the rest of the way. The announced
swim distance includes the detour to that landing. If your feet touch
bottom before a turn, auto-walk checks whether it can keep wading
within the same crossing or walk to the exit. If you get stuck wading
up the bank, it can try a short walk around the obstruction to the
same exit. It can also check a longer swim around an obstruction on
the way to a bank or a dive. If a swimmer blocks your path, auto-walk
can steer around them. If something blocks the first turn, it can
try the other side once. If a swimmer changes direction, auto-walk
can look for a shorter way back to your route. It keeps the original
dive point.

You may swim or wade under a low bridge or pier. When wading,
auto-walk checks headroom from the bottom. With Water Walking,
it checks for enough room to stand above the water.

The way down may be off to the side. If the direct descent is blocked,
auto-walk can look for another edge where it can land and continue
toward your target. Even if the map has no path to the destination,
auto-walk can check for a descent from ground it can reach on foot.
Press **Home** to hear the distance to that edge before the description
of the drop. Once you confirm, you may start out heading
away from the target. Auto-walk checks the ground under your feet
and the landing again at the edge. If it can't verify the takeoff or
the landing, it tells you and stops before starting the descent.

### Drops, jumps and Slowfall

On a steep ramp, the uphill side can lift you higher than the ground
directly below you. Auto-walk allows for this when it estimates the drop.
It can also check how far a jump over a low wall will carry you and
look for a landing on a ledge or roof below. After a drop it checks
the next stretch from where you actually landed. Press **Escape**
during the next warning to stay there.

A heavy pack can limit how high you can jump. Auto-walk may walk up to
a low wall to save fatigue for the jump. Slowfall doesn't help you jump
higher. On a hillside, auto-walk looks for footing partway down and
estimates the damage from both drops. You can accept even when the
estimate exceeds your health.

Slowfall needs to last through the descent, including the time it takes
to reach the edge. If it may wear off too soon, the warning includes
possible damage without it. On a route with several drops, you may
have time for the first landing and run out before the next. If a
delay puts a later landing at risk, you can still cancel at the first
edge. Once you accept a warning about a spell wearing off, auto-walk
can continue when the spell runs out. Jump can
reduce the damage if it's still active at impact. Auto-walk also checks
that you can clear a lip or gap when you reach it. If the landing has
changed, you may hear a new warning. You can still accept a jump
onto damaging ground or press **Escape** to stay at the edge.

**You can still take damage.** The fall estimate is approximate, and
contact with dangerous ground can hurt you. Auto-walk checks again when
you confirm and before you leave safe ground. If you move or change
targets while you decide, auto-walk cancels the offer. If it can no
longer verify the takeoff, landing or route through the water, it
stops and tells you which check failed.

### After you confirm

Before leaving safe ground, auto-walk checks how much spell time you
need from where you actually are. A delay or detour can leave too
little time to land or finish a swim. If the risk increases, auto-walk
can pause for another decision. Press **Home** for the revised details,
**Shift + Enter** to accept it or **Escape** to cancel.

For damaging ground, the warning gives your current health and the
estimated cost at walking speed. Running may reduce your exposure.
Getting stuck can cost more. If the damage rate is unknown, auto-walk
warns you that you could die. If two hazards touch with no room to
stop, you'll hear both names before you decide. If there's room to
stop between them, you get a separate choice for each. Auto-walk checks
again before you step onto the field. You can get a new warning if a
script changes the ground, moves a hazard over your stopping point or
increases the distance across damaging ground while leaving the exit clear.

If you're already standing on damaging ground, the warning says
so. The pause holds the damage while you listen. Damage can resume
as soon as you confirm or cancel. Move clear once you take control.

If more of the map loads while you listen, auto-walk can recheck the
original route into the water, the swim and the walk from the landing.
Your choice still covers only the crossing you heard. If the approach,
the landing or the channel is blocked, auto-walk stops and tells you
what changed. If a walking route opens while you listen, auto-walk
can offer both options. Press **Shift + Enter** to take the crossing,
or **Escape** and then **Shift + Enter** to try the walk around it.

If you get stuck on the walk to a crossing, auto-walk can try a short
detour over dry ground. It can try again at a later bend once you've
made progress. It keeps the same crossing and checks the
takeoff again. A new attack on the approach can prompt another
decision. Once you enter the crossing, it keeps following
the plan during combat. You can still stop it manually. The health estimate
covers falls, damaging ground and drowning. It can't predict attacks. Slaughterfish
can still kill you during a long swim.

Auto-walk can slow down to save fatigue as you approach water or swim
at the surface. It leaves your Always Run setting unchanged. You can
accept while exhausted. If you collapse while swimming, you can
drown even at the surface.

Approval ends at the far side. Auto-walk checks the rest of the trip
from where you landed. A second hazard needs a new decision.
On the water, a new effect such as casting Water Walking can prompt
another decision. If a spell wears off as described, auto-walk can
continue over the same checked route. If a low bridge
blocks your way after you cast the spell, auto-walk can offer a detour
to the same bank. If the spell ends in the shallows, auto-walk checks
the way to shore from your feet. It can resume walking if there is
firm footing all the way to the bank.

### Diving and checking your breath

For a submerged target, auto-walk looks for room to dive and get within
reach. It asks for your agreement before you leave land. A new long swim
to an underwater target also needs confirmation if you are already at
the surface. A short, clear dive from the water can start directly if
you have enough air to get back up. Otherwise, auto-walk checks for a
closer place to dive. You can accept a dive even if you might drown
on the way down or while returning. If you select another underwater
target while submerged, the return estimate includes swimming back to
where you started and then up to air. A ceiling can block that ascent.

Press **Home** to hear how long it may take to reach the dive, swim
down and retrace the underwater path. Only the Water Breathing left
when you dive helps underwater. After it expires, you use ordinary
breath. The estimate assumes you turn back straight away and swim at
the same speed. Waiting, taking a detour or fighting can cost you air.

At a steep bank, auto-walk can look for a place to step into the water
and a swim that continues beyond it. If the way down goes under a shelf
or round a bend, listen for the distance you'll swim underwater. Press
**Home** during the warning to hear how far below the surface the target
is. If you get pushed off course near the target, auto-walk can check
for a shorter way into reach. It can turn above a shelf without
taking you deeper than planned.

**Auto-walk stops at the target. You must surface yourself.** It
won't interrupt an accepted dive when you run out of air. In open
water, aim up with **Shift + Up** and swim forward. Under a ledge,
first swim back to the opening.

Slowfall can protect you on a descent. Water Walking can keep you on the
surface, but you'll need to end it to dive. Watch your breath even if you
have Water Breathing. Press **H** to check your breath in the accessible
HUD. Auto-walk waits while the HUD is open. Close it to continue the
same crossing. Spells can wear off once you resume.

**Cancelling stops auto-walk where you are.** If you're already
in the water, you may need to surface or swim to shore yourself.
If you stop on a hillside after landing, press **Shift + Enter** to
plan the rest of the walk from there. A descent to water needs fresh
confirmation. The warning estimates the risk of a full fall over the
remaining drop. You can take less damage or none if you keep contact
with the slope.

### Obstacles and jumps

If you hear **“Jumping a low obstacle,”** auto-walk has found room for a
running jump. It respects your usual run setting on the approach and runs
for takeoff. If you hear that a narrow passage blocks the route, auto-walk
couldn't verify a clear way through. It stops before the passage.

Some obstacles only become apparent along the way. If you reach a locked or
trapped door that blocks your path, auto-walk can stop there and tell you why.

A **door leading to another area** is never opened for you either, so you can't
be teleported somewhere you didn't choose. Such a door is solid, so if one stands
across your route auto-walk simply stops against it and reports that it can't
reach the target — step through the door yourself and carry on from the other
side.

- **Start it** with **Shift + Enter** on a target.
- **Cancel it** by pressing one of your forward, back, left or right movement
  keys, or by selecting a new target and starting again. Jumping, sneaking and
  turning do not cancel it, and neither does Space — so you can walk to a door and
  open it the moment you arrive.
- **It moves at your normal speed**, using the same controls as walking there
  yourself: walking by default, running while you hold your run key (**Shift** by
  default), and the other way round if you have "always run" switched on in
  Controls. Holding the run key does not cancel the walk, so you can speed up and
  slow down freely along the way.
- On arrival it announces "Arrived at *name*." A person or object must be
  within reach, even when you're directly above or below it. If auto-walk
  can't find a route to that level, it tells you. It may still offer
  a drop toward a lower target. Listen for “This crossing only.”
  If you can already reach an item or container, even through an open
  shelf, auto-walk announces arrival without moving. Press **Space** to
  interact with it. Auto-walk also checks whether you can talk to a person
  or reach a door or item as you take the last step.
  If you still stop just short, it checks whether you can take one
  more step on solid ground to get within reach.
  On a slope you may be standing above or below the expected spot.
  If you can't walk to it, auto-walk can check once for another approach.
  If it still stops short, it faces the target and tells you the distance
  and any significant height difference. If you are close enough but
  something blocks the interaction, you will hear that too. You can use
  the audio beacon (**Ctrl + Enter**) to follow the last stretch by ear.

Auto-walk follows the game's navigation mesh — an invisible map of walkable
ground that the engine builds in the background as you explore. Auto-walk may
pause briefly to let a door swing open or wait for more of an outdoor route to
load. If you get stuck, try the tips below.

---

## Tips and tricks

A few things that aren't strictly part of the mod, but make the game far smoother
to play blind.

- **If auto-walk gets stuck while running, try walking.** Slowing down can help
  you make a tight turn or get through a door that swings toward you. With
  "always run" on, restart auto-walk with **Shift + Enter** and keep holding
  your run key (**Shift** by default) to walk. Release it once you're past the
  tricky spot to resume running.
- **Get reliable Levitation as early as you can — it is the single most useful
  thing you can carry.** Vertical movement is where blind play is hardest:
  navigation routes you around the ground floor well, but it can't fly you up to a
  ledge, across a gap, or out of a pit, and some places (deep Dwemer ruins,
  shafts, broken stairways) can leave you genuinely stuck on foot even when a
  sighted player would just hop up. A Levitation spell or a stack of Levitation
  potions turns every one of those into a non-problem: rise straight up, drift
  over, done. It is worth far more to you than to a sighted player. Buy potions
  whenever you see them, and pick up the spell as soon as you can afford it.
- **Why not just teleport out?** Recall, Almsivi Intervention and Divine
  Intervention will get *you* out of a bad spot, but they leave any follower or
  companion behind, stranded where you were — which usually creates a bigger
  problem than the one you escaped. Levitation keeps you and your companion
  together.
- **Mark and Recall your home base.** Cast Mark somewhere central (your house, a
  guild hall) and you can Recall back to it to sell, store loot, and resupply
  without a long manual trek. It's a fast-travel point you control — just
  remember the follower caveat above if anyone is travelling with you.

---

## Troubleshooting

### Auto-walk gets stuck, stops short, or won't reach something

This is the most common rough edge. Auto-walk depends on the navigation mesh,
which the engine generates in the background — and on a busy or slower machine it
can lag behind, leaving a temporary gap in the route. Try these in order; the
first one fixes it most of the time:

1. **Just start auto-walk again.** Re-issuing it (**Shift + Enter**) forces a
   fresh route against the now more-complete navigation mesh. This alone resolves
   most stuck situations. If you got stuck while running, try the same route
   at [walking speed](#tips-and-tricks).
2. **Wait a few seconds, then try again.** If you've only just entered an area,
   the navigation mesh may still be building. Standing still for a moment lets it
   catch up, then a fresh auto-walk routes cleanly.
3. **Take a few manual steps, then try again.** Walking forward a little (which
   also cancels auto-walk) moves you to a spot with a clearer route. Nudging
   forward and slightly to one side past the stuck point, then re-issuing
   auto-walk, very often works.
4. **Use the audio beacon.** Turn it on with **Ctrl + Enter** and follow the
   sound. When the path is something auto-walk can't model (a tricky doorway,
   stairs up to a balcony), your ears can thread it where the router can't.
5. **Walk to a closer target first.** Pick a nearer object on the way (cycle to
   it with Page Down, or jump to a category with Ctrl + a number) and auto-walk to
   that, then continue from there. Breaking a long trip into legs sidesteps a
   single bad spot.
6. **As a last resort, reload.** Reloading your save rebuilds the area fresh and
   clears a one-off bad state.

### When auto-walk can't get there at all

Some places simply cannot be walked to — a ledge you levitated up to, the far
side of a gap, a spot the engine's route map doesn't connect. Press
**Ctrl + Shift + Enter** to teleport straight to the selected target.

**Treat this as a genuine last resort.** It ignores whatever stands between you
and the target: locked doors, walls, and routes the game expects you to find for
yourself. Used too early it can drop you somewhere you were never meant to reach
yet, which can break quests or scripted events — sometimes with no obvious sign
that anything has gone wrong. Explore properly and let auto-walk try first.

Because of that, the first time you use it you get a warning asking you to
confirm, with three choices: cancel, teleport this once, or teleport and stop
warning you. Cancel is selected when the warning opens, so pressing Enter out of
habit does nothing. If you pick *"Teleport and stop warning me"*, the warning
stays off from then on (including after restarting); set `accessibility teleport
warning acknowledged` back to `false` in `settings.cfg` to bring it back.

It is not fast travel, and two limits are not negotiable:

- It only reaches about **58 metres**. Anything further says *"… is too far to
  teleport to."*
- It is **unavailable during character creation**, where jumping ahead would
  break the game's own scripted opening. It says so if you try.

Followers within range come with you, so you won't strand a companion.

### Getting unstuck with the console

Rarely, the game can put you somewhere it has no way out of. The console is the
escape hatch, and it now works even with another window already open.

The known case is a **conversation topic that loops forever** — every option
returns you to the same line and none of them ends it. Open the console and type
`TM` (then Enter) to hide the menus, which breaks the loop; `TM` again puts them
back. Saving and reloading does *not* help here, so without this you would have
to abandon your progress.

A few things that are **not** the cause, so you don't waste time on them: where
your mouse or camera is pointing has no effect on auto-walk (it controls your
facing itself), and it isn't tied to a specific save being broken.

### Auto-walk is more likely to struggle when…

- You've **just entered** a cell or a large exterior area (the mesh is still
  building).
- Your **computer is under heavy load** — recording software, voice chat, a
  digital audio workstation, lots of browser tabs, etc. The mesh is built on
  spare CPU, so heavy background load makes it lag. Closing some of that, or
  pausing a moment before auto-walking, helps.
- You're running a **mod that shrinks the player's collision size** (see the next
  section) — these help in tight spaces but can struggle in complex multi-level
  Dwemer ruins.

### Mods that shrink the player's collision box ("Jammings off")

**Start with OpenMW's default Axis-Aligned Box and stock character meshes.**
If you already use Jammings Off, you can keep it. The smaller collision box
helps in some tight gaps, but it can also change the route auto-walk takes.

Auto-walk uses the player's collision size to find a route indoors. Where the
navigation mesh doesn't connect, it may follow the game's hand-placed waypoints.
On steep stairs, auto-walk now moves closer to the turn before heading for the
next waypoint. You can still fall with either character size.

On routes that use fall protection, auto-walk tries to return you to safe
ground if a drop threatens a large share of your remaining health. If you hear
*“The path drops away. Auto-walk returned you to safe ground,”* try another
approach. Smaller falls can still hurt you.

- **Carry a levitation option** (spell, potion, or scroll) when exploring Dwemer
  ruins and other complex multi-level interiors. If auto-walk reports it can't
  reach somewhere safely, a short levitate gets you over the crest, then walk on.
- **"Jammings off" is a data-files-only mod** (no plugin/ESP/ESM, just replacement
  meshes), so it's safe to toggle on and off whenever you like — you can leave it
  on for general play and switch it off before a Dwemer ruin if you'd rather have
  stock routing there, with no effect on your save.

### A target says "Arrived" but you can't interact with it

Auto-walk now only declares arrival when the target is genuinely within reach, so
this should be rare. If it still happens, you're likely separated from the target
by a level the router treated as "close enough" — step a little to the side and
auto-walk again, or use the beacon to approach from the right direction. (Arrival
onto people and creatures requires being on the same level, and arrival onto an
object now requires being close enough to actually interact with it — so a coin on
a high ledge directly above you no longer reads as "arrived". If you still see a
false arrival, it's worth reporting.)

### Marks and your mod list

Marks you put on objects with **K** are stored per save and survive changing your
mods: install, remove or reorder plugins and your marks stay on the objects they
were put on.

Two things are worth knowing:

- If you **uninstall the mod an object came from**, its marks are dropped. The
  object no longer exists, and keeping the mark would mean reading your label out
  on some unrelated object instead.
- Marks made with **builds before 9 August 2026** can't be protected
  retrospectively — those older files didn't record the information needed to
  identify the objects. They keep working as long as your load order stays as it
  is, but if you change your mods they may disappear and have to be redone. Any
  mark you make from this build onward is safe.

### The game crashes on startup with a "Resource not found" error

The `.bsa` archives aren't ticked in the launcher. See **Manual setup** above.

### I hear nothing / speech stopped

- Make sure your screen reader or the system speech output is actually running.
- Toggle the accessible HUD with **H** to force a fresh announcement.
- If speech died after a long session, save and reload, or restart the game.

---

## Updating (full packages)

Updates are supplied as **full packages**, not executable-only patches. The
engine, launcher, other tools, libraries and resources must match. In particular,
do not copy only `openmw.exe` from this build into an older installation.

For a manual update, back up your saves and extract the full package into a new
folder. Keep the previous installation until you are satisfied with the new one.
Both installations use the same settings and saved-game folder unless you
explicitly configure them otherwise. Read the save-compatibility warning under
**Playing** before loading your character in the new build.

---

## Reporting problems

When something goes wrong, the most useful report includes:

- The **Project Hortator beta date and OpenMW version**. Press
  **Ctrl + Alt + V** at the main menu or during play to hear both.
- **What you were doing** and **where** (the cell or area name — press **L**).
- What you **expected** to hear, and what happened instead.
- Whether it's **reproducible**, and if so, the exact steps.
- For auto-walk problems: whether your machine was **busy** at the time, and
  whether **retrying** auto-walk eventually worked.
- The OpenMW log file, which records diagnostic detail that helps pin down
  problems: `Documents\My Games\OpenMW\openmw.log`.

**Copy the log before starting OpenMW again.** Each launch replaces it.
If auto-walk goes wrong while you're moving, you can stop it as usual.
Note the destination and approximate time so we can find the attempt.

Auto-walk keeps up to 64 recent movement samples in memory. A refusal,
stop, recovery attempt or loss of health can write these to the log.
They include in-game positions, movement controls, health, fatigue,
breath and Slowfall time. The log records the warning, any confirmation,
dive times, remaining Water Breathing and the reason a crossing ended.
A walk that loses health also records how it ended. No test mode is
needed. The log stays on your computer until you share it. Review it
first if you'd like to remove personal folder names.

Thank you for testing, and for helping make Morrowind playable for everyone.
