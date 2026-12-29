# Project Hortator Changelog

A running log of screen-reader accessibility features added to this OpenMW fork.
Newest changes are listed first. (OpenMW's own engine changelog lives in
`CHANGELOG.md`.)

## 2026-12-29 — Keys and locked doors

- Auto-walk uses keys you carry to open ordinary doors along your route.
  If a lock blocks you, you’ll hear where the door is, which key it needs
  and whether you have it. The scanner selects that door when your filters
  allow it, so you can find it among doors with the same name.
- Trapped doors and doors leading to another area still require manual activation.

## 2026-12-29 — Spoken version information

- Press **Ctrl + Alt + V** in a menu or during play to hear the Project
  Hortator beta date and the OpenMW version. You can check both from the
  main menu before loading a save.

## 2026-12-29 — OpenMW 0.52.0 final release

- Updated from RC4 to OpenMW 0.52.0 final. This fixes a lighting problem
  on Windows PCs with Intel Gen8 graphics. Install the full Hortator beta
  to get the updated shaders. The engine-only patch leaves them unchanged.

## 2026-12-29 — Choosing a dangerous crossing

- Auto-walk now pauses for your decision even when it expects a fall,
  several drops, damaging ground or drowning to kill you. **Home** gives
  details. **Shift + Enter** accepts one crossing. **Escape** cancels.
- If Water Walking ends during a one-way drop, auto-walk still stops
  in the water. If you have to confirm the swim again, the warning
  tells you where you'll stop.
- If a moving hazard covers more of your path, auto-walk checks the
  distance again before you step onto it. You can cancel or accept
  the higher damage estimate even when the exit is still clear.
- If a walking route opens while you listen, you can still choose the
  original crossing if the way is clear.
- If damaging ground appears during a walk, auto-walk checks for a
  way around it and can pause before you step onto it. When two
  hazards meet with no room to stop between them, you hear both
  names. You can decide again if a script replaces a hazard or moves
  it over your exit on the way there. If the damage rate is unknown,
  you hear a warning about it.
  If you're already on damaging ground, you hear that damage can resume
  when you confirm or cancel. Listening to the warning no longer costs health.
- For a dive, including the submerged Broken Broadsword, you can hear
  how much Water Breathing should remain when you dive, how much breath
  you have after that and how long it may take to get back. If you
  choose another target underwater, the estimate includes the ascent
  from your starting depth. You must surface yourself.
- Auto-walk can steer around a swimmer on the last stretch before
  a dive. If the first turn is blocked, it can try the other side
  once and turn back toward the dive point when there's room.
  If you get pushed off course underwater, it can check for
  a shorter stroke that puts the target within reach. If your foot
  catches while wading between two swims, auto-walk can check for
  room to step back and go around the obstacle.
- **Alt + Shift + Enter** requests a nearby drop, jump across a gap
  or walk over damaging ground toward your target. You can ask even
  if you can walk around it or can't continue from the landing.
  Auto-walk warns you if you could land in water or on ground that
  can keep hurting you. If the landing becomes dangerous on the
  way to the edge, you can decide again before you jump.
- Auto-walk checks whether Slowfall or Jump should still protect you
  at landing. It now accounts for how fast you fall on a straight drop.
  If a delay leaves you at greater risk on a later drop, you can
  decide again before the first one. The game applies damage normally.
  You can take over with a movement key. Accidental falls and unexpected
  swims still have their usual safeguards.

## 2026-12-28 — Walking into speaking range

- Auto-walk now takes the last step toward a person when the route ends
  just inside speaking range. You can press **Space** to talk without
  having to step forward manually.

## 2026-12-28 — Reaching objects on open shelves

- **Space** can now reach a visible chest or item through a shelf opening.
  If you can already reach it, **Shift + Enter** announces arrival without
  moving or opening it. Lockpicks and probes use the same check.

## 2026-12-28 — Reaching a lower level or an underwater target

- **Delays before a crossing.** Auto-walk checks the spell time left
  against the distance still to go before you leave safe ground. If a
  delay costs you protection, it stops or asks you to accept the revised
  risk. It refuses a fall it expects to kill you.
- **Damaging ground.** The warning now gives the estimated health cost
  and your current health. Home explains how time on the surface affects
  the estimate.

- **Descending in stages.** Auto-walk can find a way down via a lower
  ledge or roof, including a jump over a low wall. It checks where you
  could land and whether you can continue. You decide at each drop.
  The first warning includes the expected health cost of later falls.
  When you accept, auto-walk can check the same route even if more
  of the map has loaded while you were listening. Auto-walk can pick
  a different ledge if a post blocks the approach. It also lines up
  more closely on sloping edges before checking the landing. When
  you land on a narrow ledge, it can recognise stable footing even
  if part of the ground slopes away under you.
- **Entering the water.** Auto-walk can look along a steep bank for
  room to step in. It can plan a dive under a shelf or round a bend.
  Press **Home** during the warning to hear the depth and the length
  of the underwater route. You still need to get back to air yourself.
  If a drop into water is blocked, you can also hear whether the
  search hit its limit looking for another way in.
- **Getting past an obstruction.** Auto-walk can steer round a swimmer
  and rejoin the same crossing. If your feet touch bottom on the way
  to a dive, it can check a turn from the shallows or step round
  an obstruction and continue to the same dive point. On foot it
  can get past a blocked bend, pick up a climb partway up a hill
  or reach a door on a step.
  If you slip on the way up to a crossing, it can step across the
  slope to get you back on the same path. It can also walk around
  someone blocking the path well before a drop. If you get stuck
  trying to climb onto a rock at a door, auto-walk checks whether
  you can already open the door from where you stand.
- **Hearing the warning.** The game now finishes pausing before
  auto-walk announces a crossing. If you're in combat, you'll hear
  your remaining health. A hit just before the pause no longer
  cancels the walk as soon as you accept.
- **Waiting for the map.** When a new outdoor walk needs more of the
  map, the game can pause before you move. Your spells keep their time.
  Press **Escape** to cancel.
- **Long detours.** Auto-walk announces the distance when the walk to
  a nearby door or object takes you a long way round. It also warns
  you about a long approach to a crossing. If a hit leaves you at
  half health or less on a detour, you can stop or choose to keep
  going. On shorter walks to outdoor doors and objects, you can get
  the same choice if you're pinned in place or going round a blockage.

## 2026-12-27 — Walking round a hillside

- **Finding a way up.** Auto-walk can follow a longer path to a door
  above you, even if you have to walk downhill first. It checks for
  solid ground across gaps in the map and looks for a spot where you
  can use the door.
- **Getting round a steep turn.** If the hillside keeps sending you
  back to the same spot, auto-walk can take a wider turn and rejoin
  the path. If you slip to one side, it can take a short step back
  onto solid footing.
- **Coming out of the water.** Auto-walk can approach the bank at
  an angle and continue up a hill on the far side. A walk uphill can
  start with a descent into water. You still decide whether to cross.
- **Waiting for a route.** If the way round a hill is still loading,
  auto-walk can wait for up to about ten more seconds while the map
  keeps filling in. A movement key still cancels the walk.

## 2026-12-26 — Reporting auto-walk problems

- **Movement history.** If auto-walk stalls, stops or loses health,
  OpenMW can include recent movement and health readings in the normal
  game log. This also works when you stop the walk yourself. Copy
  `openmw.log` before restarting the game to keep the report.

## 2026-12-26 — Finding a way out of the water

- **Wading up a bank.** Auto-walk can finish climbing a shallow ramp
  before checking the rest of the walk. This avoids asking you to
  confirm a second swim when you're already walking out of the water.
- **Getting past a blocked turn.** If the same turn catches you twice,
  auto-walk can check for a way round on foot and rejoin the path
  beyond the obstruction. If that detour fails, it checks the route
  from where you stopped and gives you time to take a step on the
  new path before deciding you're still stuck.
- **Jumping onto a ledge.** Auto-walk can start moving forward sooner
  if the game slows down during a standing jump. This helps you clear
  a high lip before you start falling.
- **Walking along a bank.** Auto-walk checks for deep water between
  points on a walking route. If a turn would take you into swimming
  depth, it can stop and check again from where you're standing.
  You still decide whether to take a proposed swim.
- **Finding a bank.** If the map is still loading when you start a walk
  at the surface, auto-walk can check again as nearby terrain loads.
  It waits up to eight seconds and skips the wait during combat or a
  timed movement effect. You still choose whether to start a long swim.
- **Getting ashore.** Auto-walk can check another route from the bank
  if the first path beyond the water is blocked. If you get stuck while
  wading out, it can try a short detour on foot to the same exit.
- **Distant destinations.** If the terrain near your destination loads
  during a search, auto-walk can check for a way to walk there before
  offering a crossing or giving up. This check adds no wait for the map.
  If a search falls short while nearby terrain is still loading, you can
  hear that after the reason for the stop.
- **Reaching a door.** On a slope, auto-walk checks during the last
  step whether you can already use the door. It can stop within reach
  before a turn takes you away from the door again.
- **Near obstacles.** Auto-walk can walk around obstacles on a long
  straight path. After a running sidestep, it checks the route from your
  new position so it can avoid steering you back into the same obstruction.
  When trying again on a slope, it can leave more room to turn uphill.
  While wading out of the water, it keeps the turn short so you can
  still use a narrow bank.

## 2026-12-25 — Auto-walk on long detours and tight turns

- **Long detours.** Auto-walk can check for a way round from the
  destination as well as from your position. It verifies the whole walk
  in your direction before using it. If the map updates and a longer
  route replaces a blocked shortcut, auto-walk measures progress along
  the new route, even while you are walking away from the target.
- **While the map loads.** Auto-walk can tell you when it is waiting
  for a detour to load, including the way back from a distant bank.
  After the ground under you loads, it skips
  further waits during combat or a timed movement effect such as Slowfall.
- **Searching near hazards.** Auto-walk can skip repeated checks
  for distant lava and floor traps while searching a large area.
  It still checks the surface under your feet, including on bridges.
- **Tight turns and hillsides.** Auto-walk checks the ground beside
  a narrow path. If it finds no way out at the start, it can check
  again with smaller steps. It can also back up to turn, walk
  around a person or creature, or check for a new route if more of
  the map has loaded. When you step past a turn on a detour, it checks
  whether you can keep going from there before turning you back.
  It stops if you keep sliding back to the same spot.
- **Uneven ledges.** Auto-walk slows down and lines up for a jump or
  drop. On steep ramps it checks how high you stand on the uphill
  side and includes that height in the fall estimate. It also adjusts
  when to move forward as you rise in a standing jump, so a single
  slow frame at takeoff has less effect. It tells you if you drift back
  down on the starting side.
- **Reaching doors.** When a hillside or wall blocks the closest
  approach, auto-walk can check for a way round to the other side
  of the door. It checks whether you can use the door from there.
  On uneven ground it also checks the step under you so it can finish
  the walk instead of stopping just outside your reach. If the slope
  leaves you at a different height, it can look for another approach
  from where you stand.
- **Confirming a swim or descent.** If more of the map loads while
  you listen, auto-walk can check the original way into the water,
  the swim and the walk from the bank again. Your choice still covers
  just the crossing you heard. On the way to the edge, auto-walk can
  take a short detour over dry ground if you get stuck.
- **Finding a bank.** Auto-walk can keep looking for a way out of
  the water even if it finds several ledges on the starting cliff.
  It can turn through shallows and take smaller steps near a door
  or narrow turn on the far side. When you find your footing,
  it can check for a way to walk the last few steps to the bank.
- **Bridges and piers.** A small seam between planks can be safe
  to walk across. Auto-walk checks for support on both sides of
  the seam and for enough room to pass.
- **Low bridges.** Auto-walk checks for room to swim, wade or stand
  on the water under a bridge or pier. If you cast Water Walking
  during a swim, it can offer a detour to the same bank.
- **Short dives.** From the surface, auto-walk checks for enough air
  to dive and get back up. If a direct dive leaves too little air,
  it can look for a closer place to dive.
- **Why you stopped.** You can hear if auto-walk lost a moving target,
  couldn't catch up, met someone in the way, or stopped making
  progress. If fall protection moves you back to safe ground, the
  announcement tells you that you moved.
- **Route checks.** Auto-walk can tell you which part it couldn't
  check or finish, including a jump up a step, the approach, takeoff,
  landing, swim or dive. It can explain when you moved, changed targets
  or lost an effect while deciding. It also tells you if the way to
  the crossing, hazardous ground or the estimated risk changed.
  When all the steps it tried had the same problem, it can report
  a lack of room, steep ground or missing footing. It no longer
  guesses whether you can get through a narrow passage yourself.

## 2026-12-24 — Safer auto-walk routes

- **Trips with several crossings.** Auto-walk checks how to connect
  walks, jumps, descents and swims, even when the map shows only part
  of the route. It can turn away from your target to find a way through.
  You decide about one crossing at a time. At each landing it checks
  the remaining route from where you actually stopped. When the game
  loads new paths during a search, auto-walk can check the updated
  map sooner. Even if the destination is missing from the map,
  auto-walk can look for a descent from ground it can reach on foot.
- **Understanding a refusal.** If the search reaches its limit, you
  may hear which climb, descent, swim or dive it couldn't verify. You
  can also hear when a crossing needs more breath, fatigue or time on
  a spell. If another route becomes available when you confirm,
  auto-walk tells you and waits for you to start again.
- **Checking a descent.** Auto-walk checks for room to stand on a
  slope and for obstacles above a water landing. It turns and comes
  to rest before a standing jump. If the jump falls short, it tells
  you. On a clear descent, reaching the waterline no longer pulls
  you back before you swim.
- **Hazards beside the path.** Auto-walk checks for damage under the
  corners of your feet, including traps beside an otherwise clear path.
  It looks for a detour first. A stretch of damaging ground and a drop
  each need separate approval, in either order.
- **Long swims.** Auto-walk can check a way around a headland to a
  bank or a submerged target. If a later dive would leave too little air
  to surface, it warns you before an earlier drop. To conserve fatigue,
  it can slow down without changing Always Run.
- **Finishing a swim.** If you find footing early on a sloping bank,
  auto-walk checks whether it can continue wading or walk to the exit.
  If Water Walking ends in the shallows, it checks from your feet.
  It asks again if you still need to swim. If you can walk the rest
  of the way to shore, it resumes ordinary walking.
- **Attacks before a crossing.** If you take damage in combat on the
  approach, auto-walk stops before committing to the crossing.
- **Recovering from a stall.** Auto-walk can detour, sidestep or
  climb a checked step. Getting stuck repeatedly no longer triggers
  a sideways jump.
- **Getting within reach.** Auto-walk can take one last checked step
  towards a door or item, including the side of a door with an
  obstructed centre. If it stops short, it reports the distance and
  tells you if something blocks the interaction.
- **Approaching submerged targets.** Auto-walk can stop in reach of an
  underwater door or object and checks that you have room to dive.
- **Walking to a swim and landing near the target.** Auto-walk can
  now follow a detour around obstacles on the approach to water. If the
  planned exit is too steep, it checks for nearby footing where you can
  reach the target or walk on to it. In deep water, it also checks for
  submerged obstacles that can catch your feet.
- **Checking your breath while swimming.** Opening the accessible HUD
  pauses auto-walk too. Close it to continue. If you restart in open
  water beyond the nearest bank, auto-walk can offer the remaining swim
  to a checked exit. The hillside warning now labels the damage estimate
  as the risk of a full fall.
- **Restarting on a hillside.** If you stop after landing, auto-walk
  can now check the remaining slope and swim from where you stand.
  It asks again before descending and uses your current health and spells.
- **Shorter crossing warnings.** The game pauses while you decide, so
  spells keep their remaining time. You hear the main risk first. Press
  **Home** for the full plan. Auto-walk no longer suggests looking for
  a bridge or another route it hasn't found.
- **Descending a hillside with Slowfall.** Auto-walk checks for footing
  partway down a slope and estimates the damage from both drops. A short
  spell can wear off on the approach. If you accept the risk of landing
  without it, auto-walk continues when it expires. A longer spell only
  needs to last through the descent, even on a long swim.
- **Jumping over a low wall.** Auto-walk now allows for the distance to
  the wall when timing a standing jump with a heavy pack. If the estimated
  fall damage would be fatal, it tells you why it stopped.
- **Indirect descents.** If the drop straight ahead is blocked, auto-walk
  can offer a way down from a different edge. Press **Home** to hear how far you'll
  travel to get there.
- **Swimming near banks.** With Always Run off, auto-walk could stop in
  the water trying to line up with a turn beside a sloping bank. It now
  checks whether there's room to continue from where you are.
- **Hazardous crossings.** When no safe route is available, auto-walk
  can stop and describe a possible descent, gap, water crossing or stretch
  of damaging ground. Press **Shift + Enter** again to accept just that
  crossing, **Home** for details or **Escape** to cancel. It
  checks your spells and the landing before setting off.
- **Mark and Back.** Auto-walk now checks the saved height when choosing
  where to stop. It no longer announces arrival while you're on another
  floor directly above or below the saved spot.
- **Stairs and doorways.** Auto-walk avoids doubling back into obstacles
  when a stair route retraces your steps and the way ahead is clear. It
  also finishes turning in a tight doorway before moving forward.
- **Docks and bridges.** Auto-walk checks the ground under shortcuts and
  looks for a way around deep water, gaps and steep drops. If it gets stuck,
  it checks the space for a sidestep or a jump before moving. For a running
  jump up a step, it lines up first and holds that direction through landing.
  It stops if the jump would take you over an edge.
- **Getting out of the water.** If you're swimming on a trip to a land target,
  auto-walk surfaces and looks for a nearby way ashore. It tells you if it
  can't find one. If you enter damaging water from land, it keeps checking
  for health loss while you surface and climb out. You can still select a
  destination in the water.
- **Map notes, Locations and roads.** Auto-walk can reach map pins uphill
  or downhill and use a nearby clear spot when a road tile's centre is blocked.
- **Stairs and ramps.** Auto-walk follows turns between levels more closely.
  If you slide against a raised step, it can try a short hop after checking
  the landing. It checks that you can reach the person or object before
  announcing arrival and tells you if it can't find a safe route to that level.
- **Doors and narrow passages.** Auto-walk steps out of the way of a
  swinging door and steers around open panels. It checks for headroom
  under arches, detects repeated turns in a doorway and notices when a
  person blocks one side of the passage.

## 2026-12-22 — Auto-walk and scanner fixes

- **Stairs and ledges.** Auto-walk follows turns more closely on steep climbs
  and keeps the route between floors on spiral stairs. It also checks for
  navigation data for your character's collision size when you enter a cell.
- **Doors and narrow passages.** Auto-walk gives swinging doors time to open
  and can sidestep an open door that still blocks the route. It checks room
  for a jump on both sides of a low obstacle and can open a closed bar on the
  way through a counter.
- **Talking across counters.** Auto-walk looks for a spot where you can speak
  to a character from your side of the counter.
- **Recessed doors.** The scanner can recognize a visible door within reach
  even when its frame gets in the way of the collision check.
- **Outdoor routes.** If the first part of a long route ends while the next
  area is loading, auto-walk pauses and tries again.

## 2026-12-20 — Auto-walk and scanner fixes

- **Doors on other floors.** Auto-walk now uses the door's height when
  planning a route. This fixes the walk to the exit from upstairs in Old
  Ebonheart's Briricca Private Bank.
- **Blocked routes.** Indoors, auto-walk checks for alternate routes around
  locked doors, trapped doors and narrow passages before you start moving.
  If it finds no way through, it tells you what blocks the route. You can
  still target the door itself to unlock it or disarm a trap.
- **Running jumps.** Auto-walk can jump a low obstacle when there is enough
  headroom and room to land. It respects your run setting on the approach
  and allows more leeway when lining up the jump. This fixes a stop on the
  way back from Renee to the bank entrance. If you hear a narrow passage
  warning, you may still be able to cross manually.
- **Talking across counters.** Auto-walk looks for a spot where you can
  talk to an NPC without going behind the counter. It also walks closer
  when a step makes the difference, as on the stairs leading to Gaulus
  the Jailor in Ebon Tower. Press Space after arrival to talk.
- **Scanner interactions.** Space, lockpicks and probes now respect solid
  floors, walls and closed doors. If the centre of a target is hidden,
  the scanner checks for an exposed edge you can reach. This makes the
  bank's Bar Door easier to activate without sidestepping.
- **Bar Door announcements.** The scanner reports whether a scripted Bar
  Door is open, closed, opening or closing. After you activate it, you
  hear the final state when it stops moving.
- **Game shutdown.** Fixed a possible crash on exit by stopping scanner
  proximity sounds before the sound system shuts down.
- **For contributors.** The in-game auto-walk test harness runs repeatable
  routes in isolated profiles. You can add routes without rebuilding the
  engine. See `scripts/autowalk/README.md` in the source tree.

## 2026-12-19 — OpenMW 0.52 RC4 integration

- Updated the engine to OpenMW 0.52.0 RC4. Use the full package so the
  engine, tools, scripts and resources match.
- Updated screen reader controls for dialogue topics, journal entries and
  spellmaking to follow the new list controls. Spell effect descriptions
  now use the same effect ID as the selected button.

## 2026-11-07 — OpenMW 0.52 RC1 integration

- **Updated engine base to OpenMW 0.52.0 RC1.** This is an integration build,
  not the final OpenMW 0.52 release. The upstream engine changes include new
  in-game shadow settings and fixes to gameplay, menus and sound.
- **Keep pre-upgrade saves.** Earlier saves can be loaded, but saves written by
  this build cannot be loaded by the previous Hortator beta. Back up your saves
  before playing, including quicksaves and autosaves. Downgrading requires an
  older save as well as the older installation.
- **Use a complete installation.** The update needs matching tools, libraries
  and resources; replacing only the engine executable is not supported.

## 2026-10-06

- **Both Bloodmoon ending cutscenes now have spoken audio descriptions.**
  The bundled English tracks play automatically through your screen reader,
  alongside the original voices and music. Nothing needs enabling. As with the
  opening movie, slower speech rates can cause descriptions to overlap dialogue
  or fall behind the scene.

## 2026-10-02

- **Screenshot framing (experimental).** In gameplay, your screenshot key
  (F12 by default) opens a spoken capture menu. Photograph the selected scanner
  target, your surroundings in one or four directions, a wide landscape, or the
  view ahead and ground near your feet when something blocks you. Captures stay
  on your computer for you to share with a friend or an AI of your choice.
  Framing is provisional: it may need different choices or angles, and feedback
  is welcome. Hold Shift with the screenshot key for an ordinary screenshot;
  that existing feature is not experimental.

## 2026-09-28

- **"Saving..." no longer falls silent as a playthrough grows.** Saves that
  display a progress screen now announce its saving label once. Fast saves
  keep their existing notification, without an extra announcement.

- **Switching between first-person and third-person views is now announced.**
  Tap your view-toggle key (Tab by default) to hear "First person" or "Third
  person" when the change takes effect. Rebound controls work too. Holding the
  key for a temporary camera preview does not announce a view change, and
  loading a saved game does not add an announcement.

## 2026-09-24

- **Less delay when first opening Terrain after loading a game.** Preparing
  road and foyada routes now does less repeated file reading and lookup work,
  particularly with larger mod lists. The available routes and controls are
  unchanged; no settings changes are needed.

## 2026-09-23

- **Foyada travel joins the destination-route scanner (experimental).** Terrain's
  **Roads and foyadas** list can now offer journeys that leave painted roads and
  follow recognized dry volcanic channels, including the Balmora–Ghostgate
  connection through Foyada Mamaea. Such entries say "via foyada"; Space and
  Shift + Enter follow them just like road routes, even when starting in the
  channel. Terrain slopes are checked against the game's walking limit.
  The scanner names destinations, not individual foyadas: the terrain records
  do not carry those names. Recognized materials reused by mods are supported,
  but other materials may be missed. Terrain connectivity does not guarantee
  passage past rocks, buildings, gates or damaging lava objects.
- **Roads now offer destination routes instead of compass choices
  (experimental).** The scanner names each destination, its compass direction
  from your current position, and the approximate route length before you start.
  The direction to the road entrance is given separately. Space and Shift + Enter
  both join and follow the selected route; there is no direction prompt. Routes take the branches
  needed to reach their destination, including right-angle bends, rather than
  stopping because the next turn is not straight ahead. Your current named
  place and its comma-named districts are excluded; undiscovered destinations
  are included. Anonymous local road patches no longer appear as destinations.
  This replaces the earlier experimental design and may still change.
- **Joining a road no longer requires reaching an exact tile centre.** Road
  targets use the terrain's height and accept nearby walkable points. Taking
  over with another walk or lock-on now cancels the old road controller, including
  between legs. A blocked route is not announced as a road ending or a successful
  arrival. These changes do not guarantee that every painted route is walkable.
- **Road-route limits:** destinations must be reached by connected, recognized
  road textures in their named outdoor area. Bridges and unpainted gaps can
  therefore leave real routes missing; obstacles can still stop a planned walk.
  Arrival is at the road approach to the named area, not its centre. The new
  planner does not invent connections across unknown ground.

## 2026-09-22

- **Stats Window Extender navigation now follows the visual columns:** down
  the left column, then down the right. Previously the right-hand groups could jump
  ahead of Vitals, Level and Attributes. Sections still follow the extender's
  and other mods' placement rules within each column; your name remains first.

- **Extra character-sheet groups now use their real headings instead of
  internal names.** Mods such as Enumeratio put their groups inside unnamed
  containers, which previously appeared as sections like "SC_ROOT" and
  "SC_LEFT_ROOT". You now reach the groups themselves — for example, Stats,
  Combat and Magic — directly from the Stats pane. This applies to other
  Stats Window Extender mods too. Named sections and sections with stats of
  their own keep their existing grouping; hidden or empty groups stay hidden.
  The original health, magicka and fatigue group is now called **Vitals**, so
  it is distinct from Enumeratio's **Stats** counters.

- **The opening cutscene now has spoken audio description.** Its written
  introduction and visual scenes are read by your screen reader at timed points
  during the movie. Descriptions use your normal speech speed and may finish
  after their allotted window; later lines queue rather than cutting them off.
  Skipping or finishing the movie clears any remaining narration. The movie's
  original voices and music are unchanged, so at slower speech speeds the
  description may overlap them. Only the original opening movie has a bundled
  description so far; modders can supply timed description files for other
  movies, or replace the opening description with a translation or revised script.

## 2026-09-21

- **Item transfers now use Enter for the count picker and Shift+Enter for the
  whole stack everywhere.** Taking from containers or companions and storing
  items into either now match buying and selling. Previously those transfers
  used the opposite modifier order from barter. Single items still move
  immediately; equipping and using items in your normal inventory is unchanged.

- **Delete no longer opens a drop-count picker while using a container,
  companion or merchant.** Dropping items is only available in your normal
  inventory. Previously you could choose an amount in those other windows,
  but nothing would be dropped.

## 2026-09-20

- **Damaged attributes and skills are now announced in replacement character
  sheets too.** Stats Window Extender and mods built on it now say "damaged"
  when an attribute or skill needs Restore magic, just like the original Stats
  window. The warning is included when reading the row and its details.
  Temporary Drain and Absorb effects are not flagged, and Fortify does not hide
  permanent damage that still needs restoring.

## 2026-09-19

- **Mods that replace the character sheet are now readable.** Some popular mods
  rebuild the Stats window completely -- Stats Window Extender, and everything
  built on top of it such as Dignitas. Until now the replacement was silent: the
  mod switches the original window off, and the screen reader had nothing left to
  read, so the Stats pane simply vanished from the Tab cycle. It is back, and it
  now reads the mod's own character sheet rather than the original one. Your
  name, level, attributes, skills, factions and reputation are all there,
  grouped the way the mod groups them, with **Enter** to open a group and
  **Left** or **Escape** to come back out. Press **T** for the detail a sighted
  player gets from hovering a line, such as what a skill does or what the next
  faction rank requires. Values are read fresh each time you land on them, so a
  number is never a stale one left over from earlier. If you do not use any such
  mod, nothing changes.

## 2026-09-17

The original road controls below were replaced by destination routes on
23 September; see that entry and the README for current use.

- **You can now follow a road, not just find one (experimental).** This one is
  new and we would like to know what you make of it: it works, but whether it is
  the *right* shape for the job is still an open question, so it may change
  substantially or be replaced in a later release. Finding roads in the scanner
  is not experimental; only following them. Select a road in the
  scanner's Terrain category and press **Activate** (Space). It asks which way
  you want to go, and tells you where each way actually goes — *"North: 318
  metres, ends in open country, northeast overall. South: 141 metres, ends at
  Balmora."* — and the arrow keys are compass directions: Up north, Down south,
  Left west, Right east. Nothing moves until you choose, because a road has two
  ends and only you know which one you want. The whole route is walked before
  you're asked, so the description is measured rather than guessed: you get the
  distance, the place it ends at (or *"open country"* when it ends nowhere
  nameable), a warning when the road bends so far that its overall direction
  isn't the way it sets off, and *"loops back here"* when it curves round to
  where you started. This matters because roads out of a town often bend
  straight back into it. It then walks you onto the road and keeps going along
  it, confirming the destination: *"Walking to the road, then following it north,
  to Caldera."* Balmora's road runs for well over a kilometre, so roughly every 150
  metres you'll hear how far you've come and which way you're now heading — a
  road bends, so that can change. Note the difference between the two keys:
  Shift + Enter walks you to a road and stops, Space walks the road itself. It
  stops by itself when the road runs out, and won't circle forever if the road
  loops back on itself. Anything that stops a normal auto-walk stops this too: a
  movement key, combat, a hazard, or getting stuck, each reported as usual. At a
  junction it keeps going as straight as the road allows rather than stopping to
  ask, because most of Morrowind's junctions are just a road that's two or three
  tiles wide — but that does mean at a real fork it takes the straighter branch,
  so if that's not where you wanted to go, stop and pick the other road from the
  scanner. Requested by Ohylli.
- **Auto-walking to a road now puts you on it.** Walking to a road could leave
  you standing a few metres to one side of it — the same problem levitation
  shafts used to have, where you'd end up at the rim instead of in the column.
  This version required reaching the road tile's exact centre. That could itself
  cause the walk to get stuck; the 23 September redesign replaces this rule.

## 2026-09-15

- **Roads can now be found with the scanner.** People give directions by
  landmark — *"follow the road east of Balmora"*, *"take the road to Pelagiad"* —
  and roads are painted into the landscape rather than being objects in it, so
  there was previously no way to act on that beyond setting off in roughly the
  right direction. Terrain (**Ctrl + 9**) has a new **Roads** subcategory
  alongside Hazards and Shafts. Each entry is one continuous stretch of road near
  you, and as well as its distance and bearing it tells you which way the road
  runs, for example *"Road, running northeast to southwest. 24 metres, east.
  1 of 3."* — so the bearing tells you where the road is and the direction tells
  you where it goes. You can face it, beacon it or auto-walk onto it like any
  other scanner target. The direction is given as both ends because a road has no
  inherent forward, and a stretch with no single direction (a crossroads, or a
  paved area outside a building) just says "Road" rather than inventing a
  heading. This reads the game's own road surfaces, so every region is covered
  and mods that paint roads the usual way work too; paved Daedric ruin courtyards
  are deliberately left out, being decoration rather than a road anywhere.
  Requested by Ohylli.

## 2026-09-14

- **Auto-walk now moves at your normal speed instead of always running.** It uses
  exactly the same controls as moving under your own steam: you walk by default,
  you run while you hold your run key (**Shift** unless you have rebound it), and
  it is the other way round if you have "always run" switched on in Controls.
  Holding the run key does not cancel the walk, so you can change pace as you go.
  Previously auto-walk ran everywhere and ignored both the run key and the "always
  run" setting, which meant there was no way to travel at walking pace. Note that
  this changes the default: unless "always run" is on, auto-walk will now walk
  where it used to run. Requested by Ohylli.

## 2026-09-08

- **A clearer direction out of the Census and Excise Office.** In Seyda Neen, once
  the guard tells you to continue through to the next building and talk to Sellus
  Gravius, a short message now adds which way to go: the door to the courtyard is
  in the northeast corner. The office is a single cell split across two buildings
  with a courtyard between them, so Sellus Gravius appears in the scanner from the
  moment you walk in even though there is no way to reach him directly -- which
  made this the most common place for new players to get stuck.

## 2026-09-07

- **Detail lines read by T keep up with you.** Each press of **T** now cuts off
  the previous line instead of queueing behind it, so pressing T repeatedly
  through a long stack of detail lines no longer builds a backlog that carries on
  reading after you have stopped. You hear the line you are on, not the one you
  were on several presses ago.
- **Home and End jump to the first and last option in any menu.** They already
  did this inside submenus like Attributes and Skills in the stats window, but not
  in ordinary menus, so getting to the bottom of a long list — your inventory, a
  merchant's stock, the save list — meant holding Down. They now work the same way
  everywhere. Options that are hidden or belong to an inactive tab are skipped, so
  you always land somewhere you can actually use. Where a window already uses
  these keys for something else — the sliders when editing a spell effect, or a
  text box you are typing in — that behaviour is unchanged.
- **Braille display support.** Everything the mod announces is now sent to a
  braille display as well as spoken, on screen readers that drive one (NVDA and
  JAWS). Previously it was speech only, so a braille user got nothing. There is
  nothing to configure, and nothing changes if you don't use a display. This has
  not been tested on real hardware — reports welcome. Thanks to Ohylli who
  requested this and pointed at the fix.
- **New conversation topics are announced as they appear.** When a character
  mentions something that opens up a new topic, the only way to notice was to
  scroll the whole topic list after every answer, so an important lead dropped in
  passing was easy to miss completely. New topics are now read out straight after
  the line that unlocked them — "New topic: Caius Cosades." Several at once are
  read together, and a long list is shortened to the first few plus a count so it
  doesn't stand between you and the conversation. The announcement waits for the
  character to finish speaking, and **R** still repeats their line rather than the
  announcement.

## 2026-08-29

- **Follow the topic links in your journal.** Journal text mentions topics you
  have already discussed, and the game highlights those words so a mouse player
  can click one and jump straight to what people have told you about it. There
  was no way to reach them without a mouse, so the only route to a topic named in
  a quest entry was to open the topics browser and find it by letter among
  hundreds. **Page Down** and **Page Up** now move through the topics referenced
  by whatever you are reading — announced as "Caius Cosades, 2 of 5" — and
  **Enter** opens the one you stopped on. The list follows you: normally the
  topics on the visible page, or, once you are stepping entry by entry with
  **Ctrl + Up / Down**, those in that whole entry, even where it runs across a
  page break. If nothing is referenced you hear "no topics referenced" rather
  than silence, and **Backspace** takes you back to what you were reading before.
  Only topics you have actually discussed are offered, exactly as on screen.
- **Page and entry announcements now tell you if there is anything to follow.**
  When the text references topics, the announcement ends with a count — "Entry 47
  of 56, 3 topics" — so you know Page Down has something to offer
  without having to try it. Nothing is added when there are none.

## 2026-08-25

- **New "All" scanner category: everything interactable in one list.** Surveying
  an unfamiliar room meant cycling through five categories in turn — actors,
  doors, containers, items, activators — just to find out what was in it, and
  anything in a category you didn't think to check went unnoticed. **Ctrl + 0**
  now gives you all five at once, distance-sorted together, and the scanner
  starts on it instead of Actors. Entries read exactly as they do in their own
  categories, and everything you can do to a target (facing, auto-walk,
  activating, marking, searching) works the same here. The single categories are
  unchanged for when you want a shorter, more specific list.
- **Marks now follow the object, not the list you set them from.** A mark or
  note (**K** / **Ctrl + K**) was stored per category, so the same door could
  read as marked in one list and unmarked in another. Marks are now a property
  of the object, so one set in All shows in Doors and vice versa. Searching by
  note works from either.

## 2026-08-24

- **Lists in the launcher no longer trap the keyboard.** Tabbing through the
  content files, data directories or archives list moved between items and then
  wrapped back to the first one, so there was no way to tab out to the buttons
  or the rest of the window — you had to fall back on your screen reader's
  object navigation. Tab now moves out of the list to the next control, and the
  arrow keys move within it as before.
- **The Display, Settings and Import pages can now be reached from the
  keyboard.** The four page buttons at the top of the launcher were skipped by
  Tab entirely, so unless you went looking with object navigation you would
  never find three of the four pages — or know they existed. They are now in
  the tab order, and each has a shortcut: **Ctrl + 1** for Data Files,
  **Ctrl + 2** Display, **Ctrl + 3** Settings, **Ctrl + 4** Import.
- **Mods can now be reordered without a mouse.** The Data Directories and
  Archives tabs have always had Move Up and Move Down buttons, but the Content
  Files tab had none — load order could only be changed by dragging, which is
  not possible without sight. That tab now has the same two buttons, plus
  **Ctrl + Up** and **Ctrl + Down** inside the list so you can reorder a long
  list without tabbing out to the buttons after every move. Several selected
  mods move together and keep their relative order. The buttons go dim when the
  selection cannot move any further. Note that Ctrl + Up / Down would otherwise
  move the cursor without changing the selection; on this tab it reorders, and
  Up / Down with Shift still selects.
- **The launcher's tab order follows the layout again.** Everything the content
  selector adds — the master file box, the search box, the language box and the
  content list itself — was tacked onto the very end of the tab order, because
  those controls are built after the window is laid out. That put the content
  list after the profile controls, and left the new Move Up and Move Down
  buttons stranded next to the content list dropdown rather than after the list
  they act on. Tab now walks the Data Files tab in the order it is laid out.
- **Content files are announced with their position in the list.** Nothing told
  you where in the load order a file sat, so after moving one there was no way
  to tell whether it had moved, or how far. Files now read as "name, 4 of 37".
  The count follows the search box, so it always matches the list you are
  actually moving through.
- **Content files that are not in the current content list now say so.** They
  were shown in bold italics, and a note under the list explained the
  highlighting — a cue with nothing behind it if you cannot see it. Such files
  are now announced as "name, not in content list", in all three lists.
- **The launcher explains what a content list is.** The Content List box gave no
  hint what it was for. It now describes itself: a named, saved set of mods —
  which directories, archives and content files are enabled and in what order —
  so you can keep separate setups for different playthroughs.
- **The modding guide is now a general list of recommended mods, not a copy of
  one person's install.** It used to hand you a shared mod list and
  configuration file and a set of commands that reproduced my own setup exactly.
  That was easy to follow without reading, and at least one person did just
  that and ended up with far more added content than they wanted. The guide now
  describes each mod and leaves the installing to you, following Modding
  OpenMW's own instructions. The mods are grouped by how much they change your
  game — quality of life first, then rebalancing, companions, quests, and large
  additions last — so you can stop reading at the point things get bigger than
  you wanted.
- **LMM_Access can now be downloaded from the guide.** The small plugin that
  makes Daisy's Lua Multimark Mod speak had no download link, so it was
  mentioned but not obtainable. The entry now links it directly and explains
  what it announces, and notes that it needs this build rather than standard
  OpenMW.

## 2026-08-23

- **The console now tells you the record id of its target, not just the name.**
  Opening the console, or setting a target with Ctrl + T, announced only the
  display name — "Target: Arvesa Nadram." But the console's title bar shows
  sighted players the record id instead, and the id is the thing commands
  actually operate on and the thing you have to type. It is now announced as
  "Target: Arvesa Nadram, OR_Vess.", so the identifier you need is available by
  ear. Objects with no name of their own are still announced by id alone.

## 2026-08-21

- **Taking an object no longer sends the scanner back to the top of the list.**
  Picking up the item you had selected cleared the selection outright, so in a
  library with hundreds of books, taking the one at position 135 meant paging
  down 135 times to get back to the ones you hadn't looked at yet. The scanner
  now keeps your *place*: the next object in the list moves into the vacated
  slot and stays selected, so you carry on from where you were. This is what
  marking an object with K already did; taking one now behaves the same way.

- **Page Up and Page Down can be held down to run through a long list.**
  They previously ignored the keyboard's auto-repeat, so every single step
  needed its own tap. Holding one now moves continuously, and each new target
  interrupts the previous one so speech keeps up with where you actually are
  instead of falling behind. All other scanner keys still need a separate press
  each time — they perform actions, so a held key must not fire them repeatedly.

- **Auto-walk now opens doors on the way in, instead of bumping into them first.**
  Doors were only ever tried *after* the walk had already failed against them, so
  a closed door usually meant several seconds of sidestepping back and forth in
  front of it — and often the walk gave up without ever trying the handle. The
  walk now watches for a closed door ahead and opens it before reaching it, so
  you simply walk through. It sweeps a wide arc rather than looking straight
  ahead, so a door still gets opened when the walk is approaching it at an angle
  or has been knocked off course — previously the door was missed in exactly the
  cases where it mattered most. Two related fixes: a door left very slightly ajar
  counts as closed (it still blocks the doorway, but was previously treated as
  already open and left alone), and the check no longer loses track of the door
  while sidestepping. Routine doors are opened silently.

  Locked and trapped doors are never opened for you. Spotting one ahead no
  longer stops the walk, though: because the check now looks wide and several
  metres ahead, it also notices doors you are only walking past, and every
  locked house in a town was halting the walk. If a locked or trapped door
  really is across your route you will come up against it, and the walk then
  stops and tells you which it is, exactly as before.

## 2026-08-18

- **Auto-walking to a levitation shaft now puts you in the shaft, not beside it.**
  Since shafts became ordinary scanner targets they used the same arrival rule as
  everything else, which is happy to stop you at the nearest spot the game
  considers walkable. A shaft's interior is an open hole with no floor, so that
  spot is its rim — you would hear *"Arrived at Shaft"* while standing at the
  edge, and levitating from there took you up into the ceiling instead of the
  column. Walking to a shaft now finishes on the shaft's centre itself. Other
  targets are unchanged: stopping in front of a door, rather than inside it, is
  still the correct behaviour.

## 2026-08-16

- **Alt + L announces the time of day and date**, for example *"9 a.m., 16 Last
  Seed."* Knowing the hour tells you whether shops are open, whether it's safe to
  rest, and what's abroad on the roads after dark — things a sighted player reads
  straight off the light and shadows. Until now the only way to check was to open
  the Rest and Wait dialog, listen to the hour and press Escape without resting,
  which doesn't work at all while levitating, underwater, or with enemies nearby.
  The hour is reported exactly as the Rest dialog gives it, in whole hours, so the
  two can never disagree. Alt + L joins the rest of the L family: where you are
  (L), which way you're facing (Ctrl + L) and how high you are (Shift + L).

## 2026-08-14

- **You are now warned about lava and other damaging terrain before you step in
  it.** Walk within about four metres of a lava pool (or an acid pit, fire trap
  or anything else that hurts you for standing on or touching it) and you'll hear
  what it is and where — for example *"Lava, 3.4 metres north."* You get one
  warning per pool as you approach rather than a repeating alarm, and terrain
  more than a storey above or below you is ignored so a lava cave beneath a
  walkway won't nag you. Previously nothing announced damaging terrain at all: a
  wrong step in a Dwemer ruin took heavy damage every second, with no way to know
  it was there, and it burned any followers with you.
- **New scanner category: Terrain (Ctrl + 9), with Hazards and Shafts
  subcategories.** Features of the room itself — damaging terrain, and the
  levitation shafts in Telvanni towers — are now scanner entries like anything
  else, instead of each having its own key. So you cycle through them nearest
  first, hear what each one is with its distance and bearing, face one, put the
  audio beacon on it, or auto-walk to it with the keys you already use. Where a
  room has several of a kind they're lettered ("Lava A", "Lava B"). The category
  is skipped when you cycle past it in a room that has neither.
  - **Walking into a shaft no longer needs its own key.** It's just auto-walking
    to the selected Terrain entry, which puts you in the column ready to
    levitate. Auto-walk still tells you if the shaft is blocked.
  - Large pools are one entry, reported by their nearest edge, rather than a
    string of separate announcements. Detection works in mods as well as the
    original game: it recognises terrain by what its script does to you, not by
    what it's called, so a mod's own hazards are covered without needing to know
    about that mod. Lava-textured rock and cave walls are correctly ignored as
    scenery.
  - **Removed: Alt + L, Ctrl + Alt + L and Shift + Alt + L.** Everything they did
    is in the Terrain category now, and shaft details (how many floor openings it
    has) are spoken with the entry.
- **The Locations category can now be searched.** Late in a game the discovered-
  places list runs to hundreds of entries, and pressing the search key there used
  to say *"Waypoints cannot be filtered"* — leaving no way to reach a particular
  town except cycling past every other one. Search now works there as it does for
  objects: type part of a name and only the matching places are listed. Unlike
  other categories the filter isn't cleared when you go indoors or outdoors,
  since the list is the same everywhere — so you can look a place up inside, then
  step out and walk to it.

## 2026-08-13

- **Teleporting to a target now warns you first, and no longer makes you fail a
  walk before you can use it.** **Ctrl + Shift + Enter** used to require an
  auto-walk to the target to have failed first. That was meant to stop casual
  use, but it did not work as intended: it still armed readily in places you
  should not skip ahead in, while forcing anyone who already knew a route was
  impassable to sit through a pointless failed attempt. It now teleports to the
  selected target directly, and instead warns you plainly that it is a last
  resort, that it ignores locked doors and walls, and that using it early can
  break quests. Cancel is selected by default, so pressing Enter out of habit
  does nothing. Once you have read the warning you can choose *"Teleport and
  stop warning me"* and it will not ask again.
- **Teleporting is no longer possible during character creation.** Jumping
  straight to the census office exit door skipped the scripted opening and broke
  the game. The keystroke now says it is unavailable until character creation is
  finished. (The 58-metre limit and follower behaviour are unchanged.)

## 2026-08-12

- **Ladders and other doors that move you within the same area now say where
  they go.** Some mods connect parts of one large area with doors that teleport
  you -- Dwemer ladders, shafts and hatches are common examples. These used to
  announce the name of the area you were already standing in, which told you
  nothing, and several of them in one place often share the same name. They now
  describe the trip instead, at the end of the line so you hear how far away the
  ladder is first: "Dwemer Ladder. 3 metres, north. Leads up 4.5 metres, north."
  (Doors leading to a different area are unchanged -- they still name their
  destination up front.)
- **You are told when one of those doors moves you, and how to get back.**
  Because you never leave the area, nothing used to be announced at all: you
  were simply somewhere else. You now hear how far you moved and in which
  direction, plus the way back to where you set off, and the spot you left is
  added to your waypoints as "Back" so you can walk to it.
- **Mechanisms now tell you what they did.** Pulling a lever, turning a crank or
  pressing a switch reports the result -- something opening nearby, a piece of
  the room moving, or someone appearing -- rather than leaving you to guess from
  a sound. If nothing at all happens you are told that too, so a mechanism that
  is already spent, or purely decorative, is no longer indistinguishable from
  one you failed to use. This applies only to levers, cranks, switches and the
  like; picking things up and opening containers is unaffected.

  Only things the game actually gives a name to are named. Anything else is
  reported as "Something moved", never by its internal record name -- those are
  developer labels that mean nothing to a player. Invisible helper objects (the
  markers mods use for ambient sound and weather) are ignored entirely, as is
  ordinary scenery, so a passing prop is never mistaken for a mechanism. And
  because resting, waiting and travelling let hours of the world's own
  background activity run at once, using a bed no longer reports whatever
  happened to shift while you slept.
- **Inspecting a mechanism says whether it has already been used.** The state
  readout now begins with "Already used" or "Not used yet" where the script
  records it, before the detailed values.

- **New document: a modding guide with a recommended mod list.** Morrowind's mods
  work with this build, because the accessibility features are part of the engine
  rather than a separate add-on. `ACCESSIBILITY_MODDING.html` explains how to
  install a curated mod list and then customise it, and describes the mods used by
  Project Hortator's own developer -- with honest notes on which ones are worth
  your time. It is entirely optional; everything else in these documents works on
  an unmodded game.

- **Your own notes are now searchable.** A note attached with Ctrl + K is
  included in what the **/** search matches, so labelling a shipmaster "silt
  strider" lets you find them later by typing "silt". This makes notes a way to
  tag things the game names unhelpfully -- when every guard is called "Guard",
  your label is the only thing that can tell them apart.

- **Fixed: things you can reach now come first in the scanner list.** Indoors,
  the scanner groups objects by floor, so it reads out everything on your own
  level before moving to the next one. That works well in a building with
  proper storeys, but it counted anything more than about a metre and a half
  above or below you as being on a different floor. In dungeons, where the
  ground ramps and rooms sit at odd heights, a door you were standing right
  next to -- close enough to open without moving -- could be pushed to the far
  end of the list behind everything else in the room, simply because it sat a
  step or two up. Now anything close enough to actually touch is listed first,
  whatever height it is at. Floor grouping still applies to everything beyond
  arm's reach, so listing a guild hall or tower a storey at a time is unchanged.

## 2026-08-09

- **New: a complete key reference, `ACCESSIBILITY_KEYS.html`.** The readme lists
  the keys for getting around the world, but a lot of others were only ever
  mentioned in this changelog -- the keys for barter, the journal, alchemy,
  spellmaking, editing text, and so on. They are now all in one document,
  grouped by where you use them, with a final section on the handful of keys
  that mean different things in different windows (Delete, Tab, T, E). Several
  keys that were never documented anywhere are included: **Ctrl+Shift+Enter**
  (teleport to a target auto-walk couldn't reach), **Alt+L** and **Ctrl+Alt+L**
  (find and enter a Telvanni tower's levitation shaft), and **Ctrl+K** (attach a
  note to an object).

- **The readme has been corrected and brought up to date.** It described
  auto-walk as stopping and telling you when a door leads to another area --
  that behaviour was removed a month ago, so it now explains what actually
  happens. It also now covers what to do when auto-walk genuinely cannot reach
  something, how to get out of an endlessly looping conversation using the
  console, and how your marks behave when you change your mod list.

- **The audio cue reference was missing the two stealth cues.** The sounds for
  being spotted while sneaking, and for slipping back out of sight, are now
  documented along with the rest.

- **All the documentation now comes as web pages.** The read-me, the key
  reference, the audio cue list, the changelog and the licence notices are all
  included as `.html` files you can open in a browser and read with headings,
  proper tables and a contents list to jump around, instead of raw text files.

- **Fixed: your object marks vanished after installing or removing mods.** Marks
  you had put on containers -- labelling which chest holds short blades, which
  holds light armour, and so on -- could all disappear at once, and the only way
  back was to redo every one of them by hand. Installing new mods was enough to
  trigger it even when nothing you installed had anything to do with the room the
  marks were in, which made it look random.
  The reason is that each mark recorded which mod its object came from as a
  position in your load order rather than by name. Adding or removing any mod
  ahead of that one shifted the position, so the mark went looking in the wrong
  mod, found nothing there, and appeared deleted. Marks now record the mod's
  name and find it again wherever it has moved to, so rearranging your load order
  no longer disturbs them.
  If a mark's mod is uninstalled altogether, that mark is now dropped
  deliberately -- the object it labelled is genuinely gone, and keeping it would
  have meant reading out your label on some unrelated object.
  Marks made before this change cannot be rescued retrospectively, because the
  older files never recorded the names needed to identify them; they will keep
  working as long as your load order stays as it is, and any mark you make from
  now on is protected.

## 2026-08-06

- **Fixed: the console was impossible to type into while another window was open.**
  Opening the console during a conversation (or any other screen-reader-driven
  window) appeared to work -- it announced itself and showed up -- but every
  keystroke was still being read as a command for the window underneath: D read
  out the disposition, Enter pressed the Continue button, and the letters you
  typed never reached the command line. The console now takes keyboard input for
  as long as it is open, and the window beneath it goes quiet until you close it
  again, at which point you are put back exactly where you were.
  This matters for more than convenience: the console is the only way out of a
  handful of situations the game cannot otherwise recover from. The one that
  prompted this fix is a conversation topic that loops forever -- the Continue
  button just returns you to the same line, with no option that ends it -- where
  `TM` (which hides the menus) breaks the cycle. Saving and reloading does not
  help there, so until now the only option was to abandon progress.

## 2026-07-31

- **Auto-walk waits a moment for the area map when you arrive somewhere new.**
  If the game is still building its walkable-area map, auto-walk now holds for a
  moment rather than setting off with no route to follow. If the map is slow to
  arrive it simply sets off as it always used to, so it can never leave you
  worse off than before. (This was originally written up as the cure for
  auto-walk flailing on the spot just after entering an area; later evidence
  disproved that, so it is described here only as what it actually does. That
  bug turned out to be unrelated and is still open.)
- **Levitating approaches are unaffected.** Flying in high above the landscape
  and then handing over to auto-walk to bring you down onto your destination
  works exactly as it did -- being up in the air is a normal way to travel, not
  a half-loaded area, so auto-walk sets off immediately as before.

## 2026-07-29

- **Auto-walk now notices when the shaft is blocked, and says so.** In player
  strongholds the shaft doubles as an elevator, and a platform parked on another
  floor seals it completely. Auto-walk used to fly into the shaft and grind
  against the underside of the platform indefinitely, with nothing to hear.
  It now checks the column first and tells you: "Shaft is blocked 4 metres down."
- **Alt+L reports a blocked shaft too**, so you can tell whether the shaft is
  usable before you set off: "Shaft, here. 4 floor openings, nearest 1 of 4.
  Blocked, 4 metres down."

## 2026-07-28

- **New: Alt+L finds the levitation shaft** in Telvanni towers (Tel Fyr, Tel
  Aruhn, Tel Vos, and player strongholds like Tel Uvirith). These towers have no
  stairs between most floors -- the central shaft is the only way up or down --
  and until now nothing in the game told you where it was or which floors it
  reached. Alt+L answers all of that: "Shaft, 4.2 metres east. 3 floor openings,
  nearest 2 of 3, 1.5 metres up." If the building has no shaft it says so rather
  than staying silent.
- **Ctrl+Alt+L walks you into the shaft**, so you can position yourself in the
  column and then fly up or down it under your own control.
- **Auto-walk now uses the shaft to reach other floors while levitating.** It
  previously hunted for a hole in the floor with short-range probes that only
  reached about 4.7 metres, so from the top of a tower -- where the shaft is
  further away than that -- it never found the way down and gave up every time.
  It now steers to the shaft the building actually has, and falls back to the old
  probing where no shaft is recognised.

## 2026-07-26

- **Auto-walk can now descend to targets below you while levitating, instead of
  giving up on the floor above.** Previously, flying to something on a lower
  level (a person at the bottom of a Telvanni tower's levitation shaft, say)
  would wander around the upper platform for a bit and then stop with "target is
  N metres below" -- because the walk was standing on the very floor separating
  you from the target, with nowhere to sink. Auto-walk now does what a sighted
  player does: it looks around for a genuine opening (the levitation shaft, a
  stairwell void, a balcony edge), flies level to it, and drops down through it,
  easing off as it nears the target's height. This mirrors the existing climb
  behaviour for targets high overhead. If there really is no opening nearby,
  auto-walk carries on as before and still reports honestly rather than grinding
  into the floor.

## 2026-07-21

- **Reading a skill now tells you how close it is to going up.** Sighted
  players see a progress bar in each skill's tooltip; the accessible skills list
  now speaks the same thing. Inspecting a skill appends its progress toward the
  next increase (for example "Long Blade 42. Governing attribute: Strength.
  Skill progress 63/100. ..."), or "Skill increases at maximum" once the skill
  has reached 100. The percentage matches the bar sighted players see.

## 2026-07-20

- **You now hear when you're spotted (or slip back out of sight) while
  sneaking.** Sighted players get a HUD "sneak eye" that shows while you're
  crouched and unnoticed and vanishes the moment someone sees you; blind players
  had no equivalent. There's now an audio cue when a nearby character detects
  you while sneaking (your cover is blown), and a distinct, calmer cue when you
  become unnoticed again after having been seen -- so you know when it's safe to
  move. Simply crouching when nobody's looking stays silent.

- **Spell-cast announcements no longer wrongly say "at you" for a
  self-only spell.** When another actor cast a spell that only affects
  themselves -- most noticeably a companion levitating or water-walking herself
  so she can follow you -- the announcement sometimes appended "at you" (for
  example "Erisa casts Levitate at you"), because the engine still resolves a
  stray aim target for such casts and it was often the player standing right in
  front. A self-only spell can never be aimed at anyone, so it's now always
  announced plainly ("Erisa casts Levitate"). Spells that genuinely reach you
  still correctly say "at you."

## 2026-07-18

- **Auto-walk no longer chases an unreachable wandering creature in place
  forever.** If you targeted a moving NPC or creature that auto-walk couldn't
  actually reach -- for example one wandering on a ledge or across a gap the
  route can't bridge -- it would inch back and forth without ever getting
  closer, and keep doing so until you manually cancelled. It now recognises when
  it's stuck far from a moving target with no progress, stops after about fifteen
  seconds, says "Can't reach [name]," and offers the teleport shortcut
  (Ctrl+Shift+Enter) in case the target is within range. Chasing a creature you
  can genuinely catch up to is unaffected -- the timeout only counts while you're
  stuck far away.

## 2026-07-16

- **The stats screen now tells you when an attribute or skill is permanently
  damaged.** Some enemies (a bonewalker's curse is the classic example) inflict
  permanent Damage Attribute/Skill, which lowers the stat until you cure it with
  Restore magic -- and, unlike a temporary Drain, it never appears in your
  active-effects list. Sighted players see the affected number turn red; blind
  players previously had no way to tell. Now, reading your attributes or skills
  in the stats window appends ", damaged" to any stat with uncured permanent
  damage (for example "Strength 34, damaged"). Temporary Drain and Absorb
  effects, which already show in the active-effects list, are correctly not
  flagged.

- **Shift+K (marked-object view) is now a three-way toggle.** It used to just
  hide marked objects and show them again. It now cycles through three modes:
  show all objects (the default), show unmarked only (hides what you've already
  checked, so you cycle only what's left), and show marked only (focus on just
  the objects you've flagged), then back to all. Each press announces the new
  mode. Toggling an object's mark (K) while a filtered view is active still
  advances the cursor to the next visible object, in whichever direction the
  view hides.

- **"Lock onto nearest hostile" (Shift+X) now always finds an attacker,
  regardless of your active scanner filters.** Previously, if you had the
  direction filter engaged (Ctrl+Up), Shift+X would only consider hostiles in
  the compass direction you happened to be facing -- so an enemy attacking from
  behind or the side made it wrongly say "No hostiles nearby." It now clears the
  direction filter, any name search, and the hide-marked view before searching,
  so it reliably locks onto the closest attacker anywhere around you.

- **Picture-only books and scrolls are no longer announced as "blank."**
  Some books consist entirely of an illustration with no body text (for
  example *The Egg of Time* and *Divine Metaphysics*). Opening one used to say
  "This book is blank," which was misleading. It now says "This book contains
  only images, which cannot be read aloud." (and the equivalent for scrolls),
  so you know there is a picture there rather than nothing at all. Genuinely
  empty books and scrolls still report as blank.

## 2026-07-14

- **Arrow keys can now reach every option in a choice dialog, even when the
  labels vary a lot in length.** In pop-up choice boxes with a vertical list of
  options (the kind used by shrines, soul-gem prompts, yes/no questions, and mod
  menus such as Uvirith's Legacy teleport platforms), an option whose text was
  much longer or shorter than its neighbours could become a dead spot for the Up
  and Down arrows -- you could not arrow onto it, and once you landed on it with
  Tab the arrows stopped responding. Such options are now always reachable with
  the arrow keys. (Tab still works everywhere too.)

## 2026-07-12

- **Auto-walk no longer stops short when a door leading to another area is in
  the way.** Previously, walking toward (or past) a door that leads elsewhere
  would halt immediately with "that door leads elsewhere, stopping". Such doors
  are solid and never open on their own during a walk, so auto-walk now simply
  keeps going; if the door genuinely blocks the route, it falls back to the
  normal "stuck, cannot reach" handling with the teleport option. Auto-walk
  still never opens a door that would move you to another area on its own.

## 2026-07-11

- **You can now attach a custom note to a marked object.** Press Ctrl+K on the
  selected object to type a short label; the scanner then speaks it as part of
  the object's identity, e.g. \"Gjalund, Khuul shipmaster, marked\". Handy for
  labelling things whose names are hard to remember -- silt-strider caravaners,
  shipmasters, or any object you want to recognise later. Plain K still toggles a
  quick mark with no note, and Shift+K still hides marked objects. Notes persist
  with your save alongside the marks, and Ctrl+K on an already-noted object edits
  its note (submit an empty note to clear it, keeping the mark).

- **Fixed auto-walk getting stuck in an endless run-up on a slope.** The run-up
  maneuver that mounts steep steps could mistake a long, steep hillside for a
  step and charge it over and over, gaining a little height, sliding back, and
  trying again forever without ever giving up -- you had to cancel the walk by
  hand. It now engages only on genuine step-height obstacles after the walker is
  truly wedged (not merely climbing a slope slowly), and each run-up counts
  against a fixed budget that refills only when you actually get closer to the
  goal. A real flight of steps still gets taken one run-up at a time, but a spot
  that cannot be climbed now gives up promptly and falls back to the usual
  \"stuck, cannot reach\" with the teleport option, instead of looping.

## 2026-07-10

- **Fixed the signpost feature hijacking activators that share a name with a
  place.** Some interactive objects are named after the cell they sit in -- the
  Sanctus Shrine you activate to complete that pilgrimage is named \"Sanctus
  Shrine\", the same as its location. The new signpost handling saw the matching
  name and spoke a direction instead of letting the object do its job, so the
  shrine could not be used. Signpost handling is now limited to signs that
  genuinely do nothing on their own (no attached script); anything that actually
  reacts when you activate it -- like the shrine -- works normally again.

## 2026-07-09

- **Road signposts now tell you which way a place is, and how far.** Signposts
  showed up in the scanner's Activators list but only spoke their bare name
  (\"Balmora\", \"Vos\"), and activating one did nothing -- so they were useless,
  even though a signpost's whole point is pointing the way. Activating a signpost
  now speaks the compass direction and distance to the place it names, e.g. \"Vos,
  northwest, 1800 metres\". This works for places you have never visited (the case
  a signpost actually helps with), reading the direction from wherever you stand.
  A sign pointing to a landmark that is not a town on the map, or read from
  indoors, just speaks the name as before rather than guess a direction.

- **Auto-walk now climbs steep steps up to a raised door instead of stalling at
  the bottom.** Some interior doors sit at the top of a short, steep flight (a
  raised threshold in Wolverine Hall, for example). Walking to one from close by
  used to jam the walker against the bottom step and never get up it, even though
  walking back a few metres and trying again worked. Auto-walk now does that for
  you automatically: when it meets a step too tall to walk straight up, it backs
  off a couple of metres for a run-up and charges up onto it. Flights of several
  steps are taken one run-up at a time until you reach the door.

- **Auto-walk correctly announces arrival at people standing on a rise.** Walking
  to someone perched a little above you -- a Telvanni Mouth on their raised dais,
  for instance -- used to end with a misleading "so-and-so is 2 metres ahead and
  2 metres above" as if it had fallen short, even though you were parked right in
  front of them and could talk to them straight away. It now checks whether you
  can actually reach the person (the same test that decides whether you can speak
  to them) and announces "Arrived" properly. Someone genuinely out of reach up on
  a balcony still reports the honest remaining distance.

## 2026-07-08

- **Auto-walk now reaches Ashlander yurt doors.** Walking to a yurt's entrance
  (and some other oddly-built doors) used to stop a few metres short and never
  arrive -- the walker aimed at the door's hidden anchor point buried in the
  middle of the tent instead of the actual doorway you step through, so it kept
  wedging against the wrong side of the shell. It now walks to the real door
  geometry, so you arrive right at the entrance where you can open it.

- **Auto-walk no longer bails out at doors that lead somewhere.** After the fix
  above, walking to a yurt door would announce "leads elsewhere, stopping" and
  quit the moment you got close -- the walker mistook the door you were heading
  for for one blocking your way. Walking to a door that leads to another place is
  exactly what you asked for, so it now arrives normally and lets you step through
  yourself. (Doors that genuinely block the route to a different target are still
  handled as before.)

- **Auto-walk can now fly up to targets high overhead.** While levitating, walking
  to something far above you -- Divayth Fyr atop his tower in Tel Fyr, a shrine on
  a raised ledge -- used to skim you along the floor to the base and then stall
  underneath it, unable to rise. Auto-walk now climbs straight up first, in open
  space where there's room, then flies in level once it's high enough, so it
  reaches targets set well above the ground. If you're genuinely boxed in beneath
  something solid with no way up, it still stops honestly and offers to teleport
  you the rest of the way.

## 2026-07-06

- **Read the journal one entry at a time.** Reading the journal used to speak a
  whole page at once, which could be several entries run together or a fragment
  of a long one. Now, while reading, press **Ctrl+Up** and **Ctrl+Down** to move
  through the journal one entry at a time -- each dated update (or, in a topic,
  each response) is read on its own, from first word to last, even if it happens
  to spill across a page break. The page you see turns to follow along, and the
  reread key (R) repeats the current entry. It tells you where you are ("Entry 4
  of 12") and stops politely at the ends ("No more entries"). Plain Up/Down still
  turn a two-page spread and Left/Right still step single pages, so you can read
  either way.

- **Object marks now stick.** Marking an object as "already looked at" (the K
  key) used to be a scratchpad for the room you were standing in: it wiped the
  moment you left the cell, and reloading a save forgot everything. Now marks are
  permanent -- they stay put when you leave and come back, and they survive
  saving and reloading. So you can mark the crates you've emptied, go clear the
  rest of a dungeon, reload after a bad fight, and still know exactly what you'd
  already looted. Marks are per-save (each save remembers its own), and you
  remove one the same way you always did, by pressing K on it again. This does
  not change the save file itself -- the marks live in a small companion file
  next to each save, so old saves keep working normally.

## 2026-07-03

- **New: inspect an object's hidden state with the I key.** Some objects have a
  state a sighted player reads from how they look -- a lever thrown up or down, a
  switch on or off -- that was completely invisible before. This is what made the
  six-lever Dwemer door puzzle in the AFFresh mod's Grinding Hall impossible:
  pulling a lever gave no feedback, so you had no way to know which were on. Now,
  with an object selected on the scanner, press **I** to hear its state read out
  (for the levers, "on" or "off"). It works generally, not just for that puzzle:
  whatever internal state a scripted object tracks, you can hear it. Objects with
  nothing to report say so ("has no readable state").

- **The teleport escape hatch now works when auto-walk stops right above or below
  a target it can't reach on foot.** If you tried to walk to something that sits
  in a vertical gap the pathfinding can't cross -- for example a hidden lever or
  hatch a few metres below the floor you're standing on (as with some modded
  dungeon entrances) -- auto-walk would say "X is N metres below" and then leave
  you with no way to get there: Ctrl+Shift+Enter did nothing. The teleport is
  only meant to arm after a walk has genuinely failed, and this particular
  "stopped short" case was mistakenly not arming it. Now it does, so you can blink
  the short gap and reach the lever (still capped to short hops, so it never
  becomes fast travel).

## 2026-07-01

- **New: mark scanner objects you've already dealt with (K), and hide them
  (Shift+K).** Looting a room full of identical "Crate" or "Urn" containers used
  to be a memory test -- cycle in order and you're fine, but the moment you switch
  to another category and come back, the list re-sorts and you've lost track of
  which ones you already emptied. Now press **K** on the selected object to mark
  it as already-looked-at; it then reads back with a "marked" tag so you can tell
  at a glance. Press **Shift+K** to hide every marked object from the scanner
  entirely, so you cycle only through the ones you still need to check -- press it
  again to bring them back. Marks last until you leave the area (they clear when
  you change cells, just like the A/B/C letters that tell identical objects
  apart). Works in every object category (containers, items, doors, people, and
  so on), but not on map-note waypoints or map locations.

## 2026-06-30

- **Auto-walk's fall-catch no longer mistakes a steep walkable slope for a deadly
  fall.** It was still stopping you on ordinary hillsides (e.g. around Caldera)
  where you can simply walk down and take no damage at all. The check had been
  looking straight down for distant ground, but a slope has just as much "ground
  far below" as a cliff does, so it couldn't tell them apart. It now reads the
  game's own falling measurement -- the height you've actually dropped through the
  air, which the game itself uses to decide fall damage. On a slope that stays at
  zero (you're never really airborne), so the catch leaves you alone; on a true
  plunge it climbs fast and the catch still saves you before you hit. As before,
  it weighs the predicted damage against your character's health and only steps in
  for a genuinely dangerous fall.

- **(Superseded, same day) Earlier attempt: judge a drop by predicted damage
  instead of a fixed distance.** This was the right idea but used a straight-down
  ground probe to estimate the fall, which still misread steep slopes as cliffs.
  The fix above replaces the probe with the game's real airborne-fall measurement.

- **Auto-walk's fall-catch no longer interrupts normal walking with false
  alarms.** The safety net that catches you before a fatal drop was sometimes
  triggering on ordinary routes -- snapping you back and stopping the walk when
  you weren't actually going to fall. It turns out a normal route (the game's
  proper walkable map) is built so it never runs along a deadly drop in the
  first place, so the catch had nothing real to do there and only misfired. The
  fall-catch now stays armed only on the rougher kinds of route where a real
  plunge is actually possible: long cross-country walks, the older hand-drawn
  node paths used inside some multi-level ruins, and last-resort straight-line
  beelines. On everyday routes it simply stays out of your way. If you do get
  steered onto one of the riskier route types and head for a real drop, it still
  catches you exactly as before.

## 2026-06-29

- **New: teleport to an auto-walk target it couldn't reach (Ctrl+Shift+Enter).**
  Sometimes a place is obviously reachable but the game's pathfinding just can't
  work out a route -- classically after you levitate up to a ledge and there's
  no walkable path back down, so auto-walk gets within a few metres and gives up.
  When that happens, auto-walk now quietly arms an escape hatch: press
  Ctrl+Shift+Enter on that same target to blink straight to it. Any followers
  standing near you come along, so you won't strand your companions. There are
  deliberate guardrails so this can't become fast travel: it only works right
  after auto-walk has actually tried and failed to reach the target, and only
  over a short hop (roughly 58 metres) -- you can't select somewhere across the
  map and warp there. If nothing is armed it says so; if the target is too far
  it refuses.

- **Auto-walk now stops you before it walks you into lava (or any damage).**
  Some places hide treasure behind a hazard you're meant to fly over -- e.g.
  Shushishi has a lava pit below a levitation-only room. Pointing auto-walk at
  something past it used to march you straight into the lava and kill you, with
  no way to stop in time. Now, if auto-walk ever leads you onto a surface that
  starts hurting you (lava, a fire field, damaging water) and you aren't in a
  fight, the game pulls you back to the last safe ground you crossed, stops, and
  says the path crosses a hazard. As with the fall-catch, you end up alive and
  standing instead of dead, and you know that spot needs levitation or another
  way around.

- **Dialogue topics now say "disabled" when you can't talk right now.**
  Sometimes an NPC cuts the conversation short -- often a quest-gated brush-off
  like "Now isn't the time, let's clear the ship of undead and then we'll talk"
  -- after which every topic in the list stops working and only Goodbye does
  anything. Sighted players see the topic list greyed out, but with a screen
  reader there was no hint: topics still read normally and selecting one just did
  nothing. Now each topic is announced with "disabled" while the list is locked,
  so you know straight away that you have to say Goodbye and come back later
  rather than clicking topics that won't respond.

## 2026-06-28

- **Auto-walk now catches you instead of letting you fall to your death.** If
  auto-walk ever steers you off a ledge or crest and you pitch into a real fall,
  the game now grabs you: it snaps you back to the last safe ground you crossed,
  stops, and says *"Path drops off. Cannot reach … safely."* — so you end up alive
  and standing rather than dead at the bottom. This mainly matters with mods that
  shrink the player's collision box (see below), where a few tricky spots used to
  mean a fatal fall, but it's a general safety net for any auto-walk drop. If you
  ever see this catch fire on ground that *wasn't* actually a dangerous fall (a
  normal step-down or a gentle slope), please report it with your `openmw.log` —
  there's now an always-on `fall-arrest` line in the log that records each catch.

- **Reversed earlier advice: collision-box-shrinking mods ("Jammings off") are now
  fine to keep.** An earlier note had advised removing these mods because they
  could get you killed during auto-walk. With the fall-catch above, that danger is
  gone, and a slimmer body genuinely helps — it fits through tight tomb chokepoints
  a normal body wedges on. The remaining limitation is that in complex multi-level Dwemer
  ruins, auto-walk sometimes can't get a shrunk body up a crest and will stop short
  of the target rather than reach it. The advice now: **keep the mod if you like
  it, but carry a levitation option (spell, potion, or scroll) when exploring
  Dwemer ruins** — if auto-walk says it can't reach somewhere safely, a short
  levitate gets you over, then walk on. See the "Mods that shrink the player's
  collision box" section in the README.

## 2026-06-27

- **Added: the enchanting window is now fully usable with a screen reader.**
  Whether you're enchanting an item yourself or paying an enchanter, you can now
  arrow through every part of the window: the name field, the item slot and the
  soul-gem slot (press Enter to choose one from the pop-up list, or to clear a
  slot you've already filled), the cast type (Left/Right to cycle Cast Once,
  When Strikes, When Used, or Constant Effect), the list of magic effects you can
  add, the effects you've already added (Enter to adjust or remove one), and the
  read-out results — enchantment points, magicka cost, charge, success chance,
  and price. The soul-gem slot also reads which soul is trapped and its strength.
  This works just like the spell-making window, which was made accessible
  earlier.

## 2026-06-26

- **Added: the jail screen now tells you your sentence.** When you're sent to
  prison, the screen reader announces it (for example "Prison. Serving 5 days.")
  instead of leaving you with a silent, sightless wait. The list of skills that
  went up or down while you were locked up is already read out at the end as
  usual.

- **Fixed: a crash to desktop when closing an accessible menu** (seen on Cancel in
  the Recharge window, but the bug was general to every accessible menu). When a
  menu closed, the screen reader tried to hand keyboard focus back to whatever
  had it before the menu opened — but if that thing had since disappeared (for
  example a temporary picker shown while you were in the menu), the game followed
  a stale reference into freed memory and crashed. The reader now notices the
  moment such a widget goes away and simply skips the hand-back, so closing a
  menu is safe.

- **Added: the Recharge window is now screen-reader accessible.** Recharging an
  enchanted item with a filled soul gem was previously unusable without sight.
  The window now reads as a simple list you arrow through: first the soul gem
  (with its soul and value; press Enter to pick a different filled gem), then each
  of your rechargeable enchanted items — each announced with its name and current
  / maximum charge, with the full enchantment detail on the T key — and finally
  Cancel. Press Enter on an item to recharge it with the chosen gem; on success
  you hear the item's new charge read back, so you know it took.

- **Added: hear your height above ground or depth underwater (Shift + L), and a
  tidier orientation layout.** When you're flying with Levitation or diving while
  swimming, you previously had no way to tell how high up or how deep you were.
  **Shift + L** now says it: "12 metres above ground" while airborne, "3 metres
  underwater" while submerged, or "On the ground" when you've landed. To make room
  (and to keep things memorable), the orientation keys now follow one rule —
  **Ctrl is horizontal, Shift is vertical** — on both the arrow keys and L. So
  "which way am I facing?" moves from Shift + L to **Ctrl + L**, leaving Shift + L
  for the new up/down readout.

- **Added: aim your view up and down without a mouse (Shift + Up / Down).** Until
  now there was no way to look up or down, because that normally needs the mouse —
  so flying straight up with Levitation, or diving and surfacing while swimming,
  wasn't really possible. **Shift + Up** aims higher and **Shift + Down** aims
  lower, snapping through five fixed stops — straight up, up, level, down, straight
  down — and announcing where you're now pointed each time. With Levitation, aim up
  and walk forward to rise (down to descend); in water, the same aims you up to
  surface or down to dive. **Shift + Home** snaps you straight back to level.

- **Changed: auto-walk now opens only safe doors, and stops instead of grinding
  against ones it can't.** Auto-walk opens an ordinary closed door in your way,
  but it used to be unaware of three kinds it should not just shove open. Now if
  the door across your path is **trapped**, it stops and says so rather than
  springing the trap on you (which could be deadly). If it's **locked**, it stops
  and tells you, instead of spinning in place trying to wiggle through a door that
  will never open. And if it's a **door to another area** (a load door), it stops
  and says it leads elsewhere rather than potentially carrying you somewhere you
  didn't choose to go. In every case you get a clear spoken reason; deal with the
  door (disarm, unlock, or step through yourself) and start auto-walk again.

- **Fixed: auto-walk no longer gives up partway to far-off outdoor targets.**
  Walking to something a long way off across open country (say a hut a hundred-
  plus metres away), auto-walk would sometimes stop after about ten seconds and
  announce "stuck" or how far you still had to go — even though you were running
  straight at it the whole time. Re-triggering it just continued, often needing
  two or three tries to actually arrive. The cause: on a long trip only the
  ground near you is loaded, so the planned route only reaches partway and its far
  end keeps moving forward as new terrain loads in — which the "are we still
  making progress?" check misread as standing still. It now also watches whether
  you're getting closer to the target as the crow flies, so steady progress
  toward a distant goal counts and the walk carries through in one go. (Genuine
  dead-ends still stop as before — a truly stuck body or one going in circles is
  caught by separate checks.)

## 2026-06-24

- **Changed: the scanner now groups things by floor inside multi-level
  buildings.** In an interior with several storeys, cycling the scanner used to
  mix floors together by raw distance, so walking down the list could send you up
  and down stairs over and over. Indoors the scanner now keeps each level
  together: it lists everything on your current floor first (nearest first), then
  the next nearest floor, and so on — so you can sweep one storey, then move to
  the next, instead of bouncing between them. This applies to all the in-world
  categories (people, doors, containers, items, activators) and to your map-note
  waypoints. Distances within a floor are unchanged, and announcements still tell
  you how far up or down something is when it's on a different level. Outdoors the
  list stays plain nearest-first, since open terrain has no real storeys to group
  by and grouping there would only scramble the order. (Global map Locations are
  unaffected, since those are whole towns rather than spots in one building.)

- **Fixed: auto-walk no longer falsely says "Arrived" beneath an overhead
  trapdoor.** Walking to a trapdoor or hatch in the ceiling above you (for
  example in an Imperial Legion fort) could announce "Arrived" while the door was
  still several metres straight up, too high to actually open. A related case was
  fixed before, but this one slipped through a second arrival path that only
  checked how far you were horizontally — so standing directly underneath counted
  as "there". Auto-walk now also checks you can really reach the trapdoor before
  declaring arrival; when it's genuinely too high to get to, it tells you how far
  short you stopped instead of pretending you made it.

- **New: a direction filter for the scanner — show only what lies the way you're
  facing.** When an NPC tells you something is "to the north" or "east of here",
  you can now declutter the scanner to just that direction. Face the way you want
  (turn, or use the compass-snap keys), then press Ctrl+Up to engage the filter:
  every scanner category — doors, people, containers, items, places, everything —
  is narrowed to only the things in that compass direction, so cycling through
  the list no longer wades past everything behind and beside you. The filter
  follows you as you turn: rotate to a new heading and what's listed updates to
  match, so you can sweep around and sample each direction in turn. Press Ctrl+Up
  again to switch it off and see everything again ("Direction filter off"). Like
  the name search and the indoor/outdoor list, it clears automatically when you
  cross between inside and outside. It pairs with the existing facing keys
  (Ctrl+Left/Right to snap to a compass point, Ctrl+Down to turn around).

- **Fixed: auto-walk now works in multi-level interiors like Dwemer ruins.**
  Auto-walking to something on a different floor of a complex interior — the
  classic case being the steep staircases of a Dwemer ruin such as Arkngthand —
  used to fail badly: it would get you partway, then either stop short at the
  edge of a level it couldn't cross, or, going up, get caught walking up a few
  steps and back down again over and over without ever reaching the top, never
  giving up on its own. Getting back *up* and out was the worst case. This is now
  fixed, and you can auto-walk down to a lower floor and all the way back up and
  out in a single go, no manual nudging or levitation needed. Three things were
  behind the fix: auto-walk now falls back to the area's hand-authored path
  network when the automatic one leaves floors disconnected (steep stairs exceed
  what it will connect on its own); it follows that route steadily instead of
  re-planning every second, which was what made it turn around on the stairs; and
  if it ever genuinely can't get through, it now recognises it's circling and
  tells you honestly rather than walking in place forever.

## 2026-06-23

- **New: a Lua scripting API for speech output (`openmw.accessibility`).** Mods
  can now speak text through the same screen-reader backend the engine uses, via
  `accessibility.say(text)` (plus `sayRereadable` and `reread`). This is the
  foundation for making custom mod menus — which the engine's built-in screen
  reader can't see into — accessible: a small standalone "accessibility plugin"
  mod can narrate another mod's UI without that mod bundling its own
  text-to-speech and without any changes to the engine. Available to player and
  menu scripts; documented in the Lua API reference.

## 2026-06-22

- **Fixed: filled soul gems now say which soul they hold.** A charged soul gem's
  item tooltip (the T key) now reads a "Soul: <creature>" line — e.g. "Soul:
  Golden Saint" — so you can tell a filled gem from an empty one, and tell your
  gems apart, without having to compare their gold values. This shows up
  anywhere item tooltips do: inventory, containers, barter, and the alchemy and
  enchanting ingredient pickers.

- **New: the alchemy (potion brewing) screen is now fully accessible.** You can
  mix and brew potions entirely by ear. Open an alchemy session and use Up/Down
  to move through the screen: the potion-name field (press Enter to type a name,
  or keep the suggested one), the brew quantity, the ingredient filter, the four
  apparatus slots (mortar and pestle, alembic, calcinator, retort), the
  ingredients you've added so far, the resulting potion effects, your full
  ingredient list, and the Create button. On an ingredient in the list, press
  Enter to add it to the mix and press T to hear its weight, value and known
  effects; each time you add or remove one, the potion's combined effects are
  read back so you can tell when two ingredients share an effect (the
  requirement for a working potion). The brew quantity announces how many you can
  actually make from what you have (e.g. "3 of 5"), and Left/Right adjusts it
  within that limit. To make a specific kind of potion, use the filter: set its
  type to Magic Effects, open the filter values, and choose an effect such as
  Restore Magicka to narrow the ingredient list to just the ones that have it;
  the active filter is spoken and can be toggled back off. The apparatus slots
  read what's installed (or "empty") and let you add a tool via a picker or
  remove the one that's there.

## 2026-06-20

- **New: the spell-creation (spellmaking) screen is now fully accessible.** You
  can design and buy custom spells entirely by ear. Open the spellmaking service
  and use Up/Down to move through the screen: the spell-name field (press Enter
  to type a name), the list of magic effects you can add, the effects already in
  your spell, the running magicka cost, success chance and price, your gold, and
  the Buy / Cancel buttons. On a magic effect in the left-hand list, press T to
  hear its school and description; press Enter to add it. Each effect you add
  opens an editor where Left/Right adjust magnitude, duration and area (hold Ctrl
  for steps of ten, or Home/End to jump to the minimum/maximum), and Left/Right
  on Range cycles Self / Touch / Target. Press Enter on OK to confirm, Delete to
  remove an effect you're editing. Every effect in your spell reads back as a
  full line (e.g. "Fire Damage 1 to 1 points for 1 second on Touch"), so you
  always know exactly what you're building before you pay for it.

- **New: the Quick Keys menu is now fully accessible.** You can assign weapons,
  items, spells and enchanted items to the number keys 1–9 entirely by ear. Open
  the menu (default F1, or your bound key), then use Up/Down to move
  between the ten slots — each reads its number and what's in it (e.g. "Quick key
  3, Fireball" or "Quick key 5, None"). Press Enter on a slot to choose Item,
  Magic, Unassign or Cancel; the item and spell pickers that open are read like
  the inventory and magic lists (name, with weight/value/effect detail on the T
  key). Assignments are spoken back as soon as you make them.

- **New: pressing a number key in gameplay now speaks what it did.** When you use
  a quick key out in the world, you hear the result — the weapon or item name,
  "<spell> ready" for a readied spell or enchanted item, "Hand To Hand", or
  "None" for an empty slot. Slots whose item or spell is no longer available
  still give the game's usual "missing" message. No more pressing a number and
  wondering whether anything happened.

## 2026-06-19

- **New: a separate volume control for accessibility cues.** All the screen-
  reader audio cues (auto-walk approach/arrival, combat in/out-of-range, the new
  magic-expiry and journal/quest sounds) now play on their own dedicated audio
  channel instead of the shared Effects channel. There's a new **Accessibility
  Cues** slider under Options → Audio, so you can turn these cues up or down
  without affecting the game's normal sound effects (and vice versa). Defaults to
  full volume.

- **New: audio cue when a key timed effect is about to wear off.** A short sound
  now plays once when a tracked effect has about five seconds left, so a sudden
  loss doesn't catch you out — for example Levitation dropping you, or Water
  Breathing running out mid-swim. The warning covers survival- and movement-
  critical effects (Levitation, Water Walking, Water Breathing, Slow Fall,
  Invisibility, Chameleon, Sanctuary); routine stat buffs are left alone to keep
  it quiet. Effects that only last five seconds or less in the first place don't
  warn (the cue would fire the instant they're cast).

- **New: audio cues for journal updates and quest completions.** Your journal
  advancing now plays a short sound, with a distinct one when an entry actually
  *completes* a quest — so you can tell "the journal updated" from "you finished
  that quest" without opening it. If several entries are added at once, you hear a
  single cue, and a completion in the batch takes priority.

- **Change: scanner filters now clear when you move between indoors and
  outdoors.** A name search or subcategory filter (e.g. "Storage" containers, the
  "Hostile" actors view) set in one place rarely makes sense in the other, and a
  forgotten filter is a common "why can't I see this door / person / item?" trap.
  Crossing an interior/exterior threshold now drops all scanner filters and says
  "Scanner filters cleared." Walking around outdoors (crossing the cell grid)
  leaves your filter intact as before.

- **Fix: auto-walk no longer falsely says "Arrived" at an out-of-reach object
  directly above or below you.** Walking to an item on a high ledge (e.g. a Dwemer
  coin 5 m overhead) used to announce arrival as soon as you were horizontally
  underneath it, even though you couldn't possibly pick it up from there. Arrival
  at a non-actor object now also requires that the object is within activation
  (interaction) reach. A ceiling hatch you open from directly below is within
  reach and still registers as arrived, so the start-of-game hatch is unaffected;
  only genuinely unreachable overhead/underfoot objects are now correctly rejected.

## 2026-06-18

- **Change: distance announcements now use horizontal distance plus a separate
  elevation, and "stopped short" gives no advice.** The scanner read a 3D
  straight-line distance while auto-walk's "stopped short" used a horizontal one,
  so a target almost directly overhead was described as "21 metres away / 21
  metres up" by one and "4 metres short" by the other. Both now report the
  horizontal (ground) distance as the headline, with the height carried by the
  separate "N metres above/below" phrase. The "stopped short" line is also
  stripped of unhelpful suggestions ("use the beacon", "find stairs") and now
  just states the facts, e.g. "Dwemer Door is 4 metres ahead and 21 metres
  above."

- **Fix: spellcast announcements only say "at you" when the spell really is aimed
  at you.** Previously an enemy casting anything while fighting you was reported
  as cast "at you", even a self-buff or a spell aimed at your companion or summon.
  The cue now uses the engine's actual resolved cast target, so "at you" is
  reliable; spells aimed at anyone (or anything) else are announced plainly as
  "<Caster> casts <spell>." (Note: ranged bolt spells resolve their target only
  on impact, so those are announced plainly too rather than guessing.)

- **Fix: auto-walk no longer falsely says "Arrived" below a target on an upper
  floor.** Walking to a person (or creature) standing on a balcony or upper
  storey could stop on the floor directly beneath them and announce arrival,
  even though they were several metres up and out of reach. Arrival at an actor
  now requires being on roughly the same level, not just horizontally beneath
  them. When the route genuinely can't get closer, the "stopped short" message
  now also tells you how far above or below the target is, so you know to look
  for stairs or a ramp.

## 2026-06-16

- **Fix: spellcast announcements no longer drop the spell name.** Some casts --
  notably scripted helper spells fired by companions and other mods (e.g. a
  cure-disease spell that has no authored name) -- were announced as
  "<Caster> casts ." with the effect missing. The announcement now falls back to
  a name built from the spell's effects ("Cure Common Disease", "Restore Health
  and Fortify Strength", etc.) when the spell has no name of its own, and stays
  silent rather than say a bare "casts" if nothing can be resolved.

- **New: the scanner now reads a container's or door's lock and trap state.**
  When you cycle to a container or door, its spoken identity now includes the
  lock level if it is locked, "Unlocked" if it has a lock that is currently open,
  and "Trapped" if a trap is armed -- e.g. "Chest, Lock Level: 50, Trapped". This
  is exactly the information a sighted player gets from the hover tooltip (the
  trap's type stays hidden, just as it does on screen), so you get the same
  forewarning before you pick a lock or spring a trap. State is read live, so it
  updates as you unlock or disarm.

- **New: the Containers scanner category now has Plants and Storage
  subcategories.** As with Items and Actors, cycle them with Shift+PageUp /
  Shift+PageDown: **All**, **Plants** (harvestable flora -- plants, mushrooms and
  the like that you pick from), and **Storage** (everything else: chests,
  barrels, sacks, urns...). The split uses the game's own organic-container flag,
  so it stays correct for mod-added flora. (Morrowind has no data telling a chest
  from a barrel, so storage is kept as one group rather than guessing kinds from
  names.)

- **Fixed: typing in an item window's name search no longer triggers stray
  shortcuts.** In the barter and companion windows, typing a letter into the Name
  search box could leak through to the window's own shortcuts -- e.g. typing "o"
  while filtering would fire the merchant's Submit Offer. The act of filtering
  rebuilt the spoken item list, which silently knocked the reader out of
  text-entry mode mid-word, so the next keystroke was treated as a command. The
  list rebuild is now held until you finish typing, so every letter goes to the
  search box as intended.

- **Changed: target lock-on moved from K to X.** Lock onto the scanner selection
  is now **X** (and **Shift+X** still engages the nearest hostile in one press).
  This keeps the lock key under the left hand so your right hand can stay on the
  mouse to swing and aim while you switch targets.

## 2026-06-15

- **New: the scanner now tells you whether a door is open or closed.** When you
  cycle to a door it is announced as part of its identity, e.g. "Wooden Door, to
  Seyda Neen, closed" or "Wooden Door, open". The state is read live each time, so
  a door you just walked through reads "open" the next time you select it.

- **New: auto-walk now flies in 3D when you are levitating.** While airborne
  (Levitation, or a flying creature form), auto-walk used to steer only left and
  right - it flew dead level into archways and could never gain height to reach a
  raised target, and a straight line could not get through tight interior spaces
  like the Vivec Puzzle Canal. It now follows the same maze-solving path as
  walking, but aims up and down as well, so it climbs and descends along the
  route and onto raised platforms. (Note: some targets are genuinely unreachable
  by flight, e.g. a shrine sealed behind a puzzle - auto-walk will get you as
  close as the path allows and then report that it is stuck.)

- **Fixed: auto-walk now opens closed doors in your way instead of wedging
  against them.** Pathfinding routes you straight through doorways on the
  assumption the door will open, but auto-walk never actually opened them - so a
  shut door looked just like a wall and the walk would stall and eventually give
  up. Auto-walk now detects a closed door directly ahead, opens it (with the
  normal sound), announces "<name>. Opening.", and carries on through. Only
  ordinary in-cell doors are opened automatically; a door that would teleport you
  to another area is left shut (so you are never silently yanked somewhere you
  did not choose to go), and locked doors stay locked.

## 2026-06-14

- **Changed: route hazard warnings now only fire during a long auto-walk.** The
  "route crosses deep water" / "route has a drop" warnings are now limited to the
  long-distance progressive auto-walk (the cross-area bee-line where they're
  actually actionable). During ordinary short auto-walks they were either
  useless or misleading - normal pathfinding already routes around cliffs, and a
  short water crossing was being announced at the very moment you heard yourself
  splash in, too late to do anything about it.

- **Fixed: Telekinesis now extends interaction reach as it should.** Activating,
  opening, or lockpicking a target while a Telekinesis effect is active now
  works from a distance - for example opening an interior door across the room -
  matching what a sighted player gets by aiming with the spell up. Previously
  the screen-reader interaction always used your bare arm's-length reach and
  ignored Telekinesis entirely, so it would just say the target was too far
  away. The bonus only applies to things the game actually lets you manipulate
  by telekinesis (items and most doors, but not people, and not plain teleport
  doors).

- **Fixed: lockpicking and Open-spelling a locked target now respect reach.**
  Because the screen-reader lets you act on a locked-on target directly (rather
  than aiming a crosshair), it was possible to pick a lock or cast Open on a
  chest clear across the room - the distance check the game normally enforces
  was being skipped. All three interaction paths (activate, lockpick/probe, and
  Open-type spells on objects) now share one reach rule, including the
  Telekinesis bonus above. If a locked target is out of reach, lockpicking now
  says "<name> is too far away." instead of silently doing nothing, so you know
  to close the distance rather than wondering why the pick didn't fire.

- **New: choice dialogs are now navigable instead of read all at once.** Pop-up
  dialogs with a row of buttons - shrine blessing pickers, the death screen
  ("load last save?"), shrine donation prompts, companion warnings, soul gem
  use, and any yes/no confirmation - previously read the prompt followed by
  every option in one breath, with no way to pick by keyboard. They now announce
  the prompt and then the first option, and you arrow (or Tab) between options -
  each spoken as "<label>, button" - and press Enter to choose. Press R to
  re-read the prompt. This is one shared dialog type, so the improvement applies
  everywhere these pop-ups appear.

- **Fixed: auto-walk no longer gives up while chasing a moving NPC.** Previously,
  walking to a wandering NPC would often report "Stuck. Cannot reach" the moment
  they strolled away after you'd gotten close, even though you were chasing
  correctly. Auto-walk now recognises a moving target, announces "<name> is
  moving." once, and keeps following until you reach them or cancel.

- **Improved: auto-walk is better at getting around tight spots.** When something
  wedges you (furniture, a doorway, a step), the recovery now probes both sides
  and sidesteps toward whichever has more open space, instead of guessing - so it
  squeezes through narrow gaps far more reliably.

- **New: auto-walk gets you past NPCs blocking the way.** When a person is
  standing in a doorway or corridor with no room to pass (a classic Morrowind
  annoyance - they aren't part of the walkable map, so you simply can't push
  through), auto-walk now announces "<name> is blocking the way. Moving past."
  and slips past them, restoring things to normal once you are clear. If you
  genuinely cannot get through, it tells you exactly who is in the way.

- **New: auto-walk warns you about dangerous routes.** When you start walking to
  a target, the route is now checked for two hazards that could get you killed
  without warning: deep water you would have to swim across (drowning, or
  slaughterfish), and steep drops the path would walk you off. If either is
  found, you hear a single warning up front - for example "Warning: route
  crosses deep water. Consider Water Walking or Levitation." or "...has a 7 metre
  drop. Consider Levitation or Slow Fall." - so you can cast a spell or cancel
  before setting off. Auto-walk still proceeds (the warning is advisory, not a
  stop), and a route that simply stays near water will not nag you repeatedly.
  Solid bridges and jetties over deep water are not flagged.

## 2026-06-13

- **New: spell tooltips now tell you the school.** When you read a spell's
  detail in your spellbook or at a spell merchant, it now announces the magic
  school (for example "School: Destruction"), matching what the visual tooltip
  shows. As in the base game, this appears only for ordinary castable spells,
  not powers, abilities, or diseases.

- **New: the console is now usable with a screen reader.** Opening the console
  announces itself (and its current target, if any). Typing is spoken as you go,
  arrow keys read the command line character by character, and Up/Down through
  your command history reads each recalled command aloud. Command OUTPUT is now
  spoken too - results like a position readout, script errors, and tab-
  completion suggestions - so you are no longer typing blind. Ctrl+Up and
  Ctrl+Down step back through previous output line by line to re-hear it.

- **New: you can clear the console target.** Pressing Ctrl+T with nothing
  selected in the scanner now clears the console's current target (it says
  "Target cleared"), giving you a deliberate way to drop a target you grabbed
  earlier. Grabbing a target takes a snapshot, so simply clearing your scanner
  selection does not change the console target on its own.

- **Fixed: taking or storing a whole stack no longer jumps the cursor to the
  search box.** When you moved an entire item stack out of your inventory (into
  a container or companion, or by dropping it), focus jumped all the way up to
  the name-search field instead of staying near the item you just moved. It now
  lands on the neighbouring item, matching the other pane. Partial moves were
  unaffected.

- **New: you can target an object in the console without clicking it.** Many
  console commands act on a selected object, which a sighted player picks by
  clicking it in the world - impossible without aiming. Now you select the
  object in the scanner during normal play (or lock onto it), then open the
  console and press Ctrl+T to adopt that selection as the console target; it
  announces the object name (e.g. "Target: Calvus Horatius"), or tells you if
  nothing is selected. This makes target-scoped commands - setting a variable
  on an NPC, resurrecting, unlocking, and so on - usable from the keyboard.

- **New: the companion-share window is now usable.** Talking to a companion and
  choosing "Companion share" opens a window that lets you move items between
  your inventory and theirs (to manage what they carry, or to keep a contract
  companion in profit). It was previously unreadable. You can now arrow through
  the companion's items - each reads as its name and count, with the full detail
  on the tooltip key - and Tab switches between their inventory and yours. Enter
  moves the whole stack across; Shift+Enter opens the count picker for part of a
  stack. The same Enter / Shift+Enter now works for ordinary containers and
  loot too (replacing the old separate "store" key), so taking and storing share
  one key in both directions. Press E at any time to hear the companion's carry
  weight, and their profit if they are a contract companion.
  **Update, 2026-09-21:** the modifier order is now reversed: Enter opens the
  picker and Shift+Enter transfers the whole stack, matching barter.

## 2026-06-11

- **New: the Scripts tab in Settings (mod-defined settings) is now navigable.**
  The per-mod settings pages added by Lua mods - things like footstep volumes,
  camera options, or combat tweaks - were previously unreadable. You can now
  arrow through them: each setting reads as its name plus current value (e.g.
  "Always Run: Yes"), with its longer help text available on the tooltip key.
  Checkboxes toggle with Enter or Left/Right; multiple-choice settings step with
  Left/Right; and numeric fields open for typing with Enter (type a value, then
  Escape to confirm). Group headings are announced as you cross into them, and
  each group's "Reset to defaults" button is offered at its end. Settings that
  apply through the game's mod system (which take a moment to come back) are now
  spoken only once they have actually changed, so you never hear a stale value.

- **Fix: equipping an item no longer talks over a popup it triggers.** Equipping
  an item could trigger a game message (most visibly the early-game tutorial
  popup after you equip your first weapon), but the "equipped" announcement cut
  that popup's text off mid-sentence. You were then left with a modal popup you
  hadn't heard and arrow keys that seemed dead (they were - the popup had to be
  dismissed first, but you had no way to know it was there). The equip
  announcement now waits its turn instead of interrupting, so you hear the popup
  and then the equip result.

- **Fix: interior doors no longer announce a bogus destination.** Ordinary doors
  inside buildings and dungeons - the kind that just open to another part of the
  same area rather than loading a new cell - were being read as leading somewhere
  (often "to Ashlands Region", the default exterior region) because of leftover
  data on the door. The scanner now only announces a destination for doors that
  actually teleport you elsewhere, matching the game's own door tooltip. Real
  doors between locations (e.g. "Door, to Balmora, Guild of Mages") are unchanged.

- **Fix: combat range cues (and spell names) now work with readied spells.** The
  new in/out-of-range cues did nothing while a spell was readied (any spell,
  touch or target), because the player's selected spell was read from the wrong
  place - for the player, the spell chosen in the UI is not stored where it is
  for NPCs. The same underlying bug also meant the readied-spell announcement
  said only a generic "Magic ready." instead of the spell's name, and the HUD /
  quick-info "Spell:" line was blank for spells. All three now read the player's
  actual readied spell, so the range cues fire for spells and the spell is named.

- **New: audio cues for combat range, based on what you have readied.** While
  locked onto an enemy, a short sound now tells you whether you can actually hit
  it from where you stand - and it is contextual to your readied weapon or spell:
  with a melee weapon (or hand to hand, or a touch spell) it tracks melee reach;
  with a bow, crossbow, thrown weapon, or a ranged "target" spell it tracks
  whether you have a clear line of fire to the target. You hear an "in range"
  cue the moment you can hit and an "out of range" cue the moment you cannot,
  including right when you lock on, so you know your situation immediately. For
  ranged spells this means you learn you have no clear shot *before* you spend
  the magicka, instead of only finding out after the cast fizzles. These cues
  reinforce the existing spoken "Out of range" / "No clear shot" feedback, which
  can be hard to catch over the noise of a fight. (Cues require a lock-on and
  only fire when the situation changes, so they never nag.)

- **New: audio cue when your locked target dies.** In addition to the spoken
  "<Name> is dead.", a cue now plays the moment your locked-on enemy falls -
  reinforcement for the loudest moment of combat, when the speech is easiest to
  miss.

## 2026-06-10

- **New: "engage nearest enemy" in one key (Shift+K).** When a fight starts you
  no longer have to open the HUD, cycle the scanner to Actors, find the Hostile
  filter, pick the attacker, and lock on. **Shift+K** does all of it at once:
  it jumps to the nearest actor that is actually attacking you and locks on, so
  you can immediately ready a weapon and fight. If nothing is attacking you it
  says "No hostiles nearby." and does nothing. (Plain **K** still toggles lock-on
  for the current selection as before.)

- **New: jump straight to a scanner category (Ctrl+number).** Instead of stepping
  through every category with Ctrl+PageUp/PageDown, you can jump directly:
  **Ctrl+1** Actors, **Ctrl+2** Doors, **Ctrl+3** Containers, **Ctrl+4** Items,
  **Ctrl+5** Activators, **Ctrl+6** Detected, **Ctrl+7** Waypoints, **Ctrl+8**
  Locations. Each announces the category and how many are in range, then selects
  the nearest one. The last three only have anything when relevant (a Detect
  effect is active, you've dropped a waypoint, you've discovered map locations);
  jumping to an empty one just says "0 in range" rather than refusing. (Plain
  number keys are unchanged - they're still the game's item/spell quick slots.)

- **Fix: editing a text field no longer goes silent when you overwrite a
  selection.** Typing or pasting over selected text (e.g. replacing a highlighted
  save name) now speaks the new text instead of saying nothing or reading the
  wrong characters. Plain typing, backspace/delete, and paste are all handled by
  one consistent diff now.

- **Fix: auto-walk now cancels with your own movement keys.** Pressing a movement
  key to cancel a runaway auto-walk previously only worked if you used the
  default WASD layout. It now reads your actual key bindings, so remapped and
  non-QWERTY (AZERTY, Dvorak, Colemak) players can cancel too — and a key that's
  no longer movement for you won't cancel by surprise.

- **Fix: confirmation dialogs could (in theory) leave you locked out.** The
  yes/no confirmation box (used by spell delete, save overwrite, settings resets,
  etc.) suspends whatever screen is underneath it and resumes it on close. That
  resume is now anchored to the dialog's guaranteed close hook, so no dismissal
  path can leave you with a suspended screen and no input — and reopening it back
  to back can no longer strand the original screen.

- **Reliability: the accessibility layer no longer fails silently.** Added a
  single `[a11y]`-prefixed diagnostic log used wherever the speech layer gives up
  with nothing to say — a broken localization tag, or a spell/enchant/active
  effect whose data is missing from the game files. Previously these produced
  silence with no trace; now they leave a locatable line in `openmw.log` so
  problems are diagnosable instead of invisible.

- **Fix: Save screen was silent with no existing saves.** On a fresh game with
  no saved games yet (e.g. saving for the very first time), the Save screen came
  up completely silent and unusable for screen-reader users. It now announces
  itself and lets you type a name and save as normal.

## 2026-06-09

- **Save and Load screens are now accessible.** Opening Save or Load announces
  which one it is, then lets you arrow through the controls. When loading, a
  character selector (Left/Right cycles characters) precedes the list of saves;
  each save is read with its name and details (level, day, health, in-game time,
  time played, location) as you arrow onto it. Press Enter to load. When saving,
  arrow to the name field and press Enter to type a name (Escape leaves the
  field), or arrow onto an existing save to overwrite it, then arrow to OK. The
  Delete button (and overwrite/load confirmations) are spoken too; deleting a
  save announces the result. If there are no saves to load, it says so.

- **Level-up screen is now accessible.** When you gain a level, the screen
  announces your new level and its flavour text, then lets you arrow through the
  eight attributes. Each attribute is spoken with its current value and the bonus
  it would gain if chosen (e.g. "Strength: 40, +5 if chosen"; maxed attributes
  say "maxed"). Press Enter to pick or unpick an attribute (it re-reads the
  updated state), press T for the attribute's description, then arrow to OK and
  press Enter to confirm.

- **Rest / Wait screen is now accessible.** Opening Rest or Wait announces the
  current date and time and whether you're resting or waiting. Arrow to the hour
  selector and use Left/Right to set how many hours; arrow to "Rest until healed"
  (when available), the Rest/Wait button, or Cancel and press Enter to choose.

- **Snap-to-direction and turn-around keys.** New facing controls for orienting
  without a mouse: **Ctrl+Left** snaps your facing to the previous compass point
  and **Ctrl+Right** to the next (the eight points: north, northeast, east,
  southeast, south, southwest, west, northwest), so repeated presses step all the
  way around the compass. **Ctrl+Down** turns you 180 degrees to face the
  opposite way. Each announces your new heading.

- **Weapon and spell quick-cycling now speaks the selection.** Cycling your
  readied spell with the - and = keys, or your weapon with the [ and ] keys,
  now announces the spell or weapon you've just switched to. Previously this
  cycling gave no spoken feedback (the selection only showed on the closed HUD),
  so you couldn't tell what was selected without opening a menu.

- **Missing stats-pane tooltips added.** Several tooltips you can see by hovering
  the visual stats sheet were not exposed to the accessible menu; press T on
  these items to hear them now:
  - **Level** -- your progress toward the next level (e.g. "Level Progress: 6 /
    10") and which attributes will get a level-up multiplier and how big (e.g.
    "Strength x5"). This is the info the wiki describes hovering the level for.
  - **Health / Magicka / Fatigue** -- the description of what each represents.
  - **Race** -- the racial description.
  - **Class** -- specialisation and description.
  - **Faction** -- per faction, your current rank plus the next rank and what's
    needed for it (required attributes, favoured skills).
  - **Birthsign** -- its description and the powers, abilities, and spells it
    grants, each with its full effect breakdown.
  - **Reputation / Bounty** -- the in-game help text explaining each.

- **Scanner actor list no longer shifts under you while browsing.** The live
  refresh of the Actors list now happens only on the "Hostile" subcategory,
  where it's useful for tracking attackers in a fight. On the other views (All,
  NPCs, Creatures) the list stays put as you read it, so wandering townsfolk no
  longer re-sort the list under your cursor and make you lose your place or skip
  people. Distances are still accurate -- they're measured fresh each time you
  read an item, so they were never dependent on the live refresh.

## 2026-06-08

- **Enchanted items now say how they're triggered, and their charges.** An
  enchanted item's accessible tooltip previously read only the effect (e.g. the
  Demon Tanto's "Bound Dagger for 60 secs on Self") with no indication of when it
  fires. It now appends the cast type the way the visual tooltip does -- "Cast
  When Used", "Cast When Strikes", "Cast Once", or "Constant Effect" -- so you can
  tell a use-activated item from one that triggers on hit or is always on. For
  the rechargeable cast types (When Used / When Strikes) it also reads the
  remaining and maximum enchantment charge, e.g. "Charges: 60 / 80". Previously
  charges were only visible in the magic pane, which excludes on-strike weapons
  like the Firebite Dagger, so their charge was unreadable entirely.

- **Discovered locations in the scanner.** The scanner has a new "Locations"
  category listing the named places you've found on the world map -- towns you've
  visited and anywhere an NPC has marked for you ("I've marked it on your map").
  Each town is one entry (its sub-cells are merged to the town centre), and like
  waypoints you can range them, hear the bearing, and auto-walk to them. While
  you're outdoors they give a real distance and direction; from inside a building
  they're listed as "on the map" with no bearing (the coordinates aren't
  comparable indoors). The category is hidden until you've discovered at least
  one place. This fills the gap where our map pane only ever exposed your own
  custom notes, never the game's own visited/marked locations.

- **Global waypoint list + long-distance auto-walk.** The scanner's Waypoints
  category now lists ALL your map notes and your Mark across the whole world, not
  just the ones in the cell you're standing in -- so distant towns and quest
  dungeons are discoverable. Notes in the same area as you (the outdoor world if
  you're outside, or the specific interior you're currently in) announce a real
  distance and bearing and can be auto-walked to; notes in another area (other
  buildings, dungeons, other worldspaces) are still listed with their location
  name (e.g. "Balmora, different area") so you know they exist, but have no
  bearing and can't be walked to, since there's no continuous path across a door.
  Auto-walk can now cross open country cell by cell: when a reachable waypoint is
  far away, it steers toward the farthest walkable point along the route and
  keeps extending as new terrain loads, calling out the remaining distance every
  so often. If the land genuinely blocks the way (a mountain or bay), it stops
  and tells you how far short it got and suggests the audio beacon, rather than
  blindly walking you into the scenery.

- **Put items into containers.** While looting a container or corpse you can now
  reach your own inventory and store items into it -- closing the gap where you
  could take things out and drop items in the world, but not put them away. Press
  Tab (or Shift+Tab) to switch between the container's contents and your
  inventory, just like in barter. In your inventory, press S to store the
  selected item into the open container; for a stack you'll get the usual count
  picker (Shift+S stores the whole stack at once). Equipped items are unequipped
  automatically, and the container refuses anything it can't hold.

- **No clear shot warning for ranged spells.** When you cast a ranged spell like
  Fireball at a locked-on enemy but a wall, pillar, or other obstacle is between
  you and them, you'll now hear "No clear shot" -- the ranged counterpart to the
  "Out of range" warning for melee and touch spells. Ranged spell bolts fly in a
  straight line until they hit something, so an obstruction you can't see makes
  the spell harmlessly strike scenery instead of your target; this tells you to
  reposition for a clear line. It only speaks when you're locked on (which is
  what aims the bolt), and it stays silent when the path is clear.

- **Crash fix.** Fixed a crash that could happen if you loaded a save while
  auto-walking to something (or while the proximity beacon was guiding you to a
  target). The mod now cleanly stops auto-walk and the beacon when a game is
  loaded or ended, so the leftover target can't cause a crash on the next frame.

- **Accessible HUD.** Press H to open a spoken version of the on-screen HUD. The
  world pauses while it's open -- so if you're suddenly attacked you have time to
  get your bearings -- but the scanner keys and quick-info keys keep working, so
  you can find who's attacking and check your stats without the fight moving on.
  Use the Up and Down arrows to move through the items: your location, health,
  magicka, fatigue, breath (only when you're underwater), whether you're
  sneaking, your readied weapon and spell, active magic effects, and the actor
  you currently have targeted. Press Home to re-read the current item. On the
  "Active effects" item, press Enter to step into the full list of what's
  affecting you (with its strength and time remaining), and Escape or Left to
  come back out. The target item follows your scanner selection live, so as you
  cycle targets while in the HUD, it updates to show each one's health. Press H
  again or Escape to close.
- **Quick stat checks.** Even during normal play (and in the HUD), you can read a
  single stat instantly: Alt+H for health, Alt+M for magicka, Alt+F for fatigue,
  and Shift+Alt+H for the health of whatever you have targeted.

- **Enemy spellcasting announcements.** When another actor casts a spell or uses
  a scroll, you'll now hear it -- for example "Dagoth Gares casts Fireball at
  you." The "at you" is added when the caster is fighting you and the spell
  reaches outward, so you can tell an attack aimed your way from a buff someone
  cast on themselves. Casts are announced when they're nearby, or at any
  distance when the caster is targeting you; your own casts aren't announced
  (you already hear those when you ready them).

- **Reaching things on the ground.** Fixed not being able to activate objects
  whose base is sunk into the floor or terrain -- most notably Fargoth's hollow
  tree stump. Auto-walk would bring you right on top of it and say you'd arrived,
  but trying to use it claimed you were too far away with no way to get closer.
  Activation now measures to the object's surface (as the game does when you look
  at something) instead of its buried centre point.

- **Out-of-range feedback.** When you swing a melee weapon or cast a touch spell
  at a locked target that's too far to reach, you'll now hear "Out of range" --
  or "Target too high" / "Target too low" when the target is within horizontal
  reach but above or below your weapon's vertical reach (like a cliff racer
  overhead). Ranged spells you cast from a distance, such as Fireball, won't
  trigger it. The message is rate-limited so a flurry of swings won't spam it.

## 2026-06-07

- **Combat lock-on.** Press K to lock onto whatever the scanner has selected.
  Your character keeps facing and aiming at that target every moment, so melee
  swings, spells, and even lockpicks and probes connect without you having to
  line up a crosshair you can't see. It also fixes aiming at things above or
  below you, like a cliff racer overhead or a chest on the floor. Lock-on
  releases automatically when the target dies or you walk away, or press K again
  to release it yourself.
- **Picking locks and casting on things you can't see directly.** With a target
  locked on, lockpicks, probes, and touch spells like Open now work on it even
  when furniture or clutter sits between you and it -- the action uses your
  locked target instead of relying on a clear line of sight.
- **Find what's attacking you.** The scanner's actor list (renamed from "NPCs"
  to "Actors") has a new "Hostile" subcategory listing only the actors currently
  in combat with you. Cycle to it with Shift+PageUp/PageDown. While you're on
  this Hostile view the list refreshes live, so a new attacker appears right
  away as everyone moves around during a fight.
- **Weapon and spell readiness.** Drawing a weapon or readying a spell now
  announces what you've readied -- for example "Iron Dagger ready", "Hand to
  hand ready", or "Fireball ready" -- and you'll hear "Weapon sheathed" or
  "Magic put away" when you lower it again.

- **Smoother auto-walk.** Auto-walk no longer hops around for no reason on a clear
  path -- it now only does its little jump-and-sidestep recovery when the body is
  genuinely wedged against something, not when the route simply curves around a
  wall or corner. Walking to a person also works properly now: it announces you've
  arrived as soon as you're standing beside them, instead of jostling into them
  and then claiming it was stuck.

- **Repairing items.** Both repair screens are now screen-reader accessible. At a
  smith's Repair service, Up and Down move through your damaged items (each read
  with its repair price) and Enter repairs the selected one. Using a repair tool
  (hammer or prong) from your inventory opens the repair screen: the first option
  is your repair tool, which reads its remaining uses and quality; press Enter on
  it to open a picker and choose a different tool. Below the tool are your damaged
  items, each read with its condition; press T for full details and Enter to
  repair it with the current tool.

## 2026-06-06

- **Buying spells.** The spell merchant screen is now screen-reader accessible.
  Up and Down move through the spells for sale, each read with its price; press T
  to hear a spell's cost/chance and its magic effects, and Enter to buy it.
- **Bartering.** Trading with a merchant is now screen-reader accessible. Tab
  and Shift+Tab switch between the merchant's goods and your own inventory; each
  item announces its name, how many, and its barter price. Press Enter to add an
  item to the deal (buy from the merchant, or sell from your inventory) and Enter
  again on an item marked "on offer" to take it back off the table. Adjust the
  running deal with the balance keys: B reads the current total, plus and minus
  change it by one (hold Shift for 100), C types in an exact amount, and O makes
  the offer. Press G to hear your own gold, or Shift+G for the merchant's
  available gold (the most they can pay you for a sale).
- **Waypoints.** Drop a map note anywhere with the N key, then scan, face, and
  walk to your dropped notes, Marked locations, and existing map notes in the
  current area. The audio beacon works with waypoints too.
- **Smarter auto-walk.** Auto-walk now reaches far more destinations: it can
  approach doors set into walls and route up to targets on raised areas instead
  of getting stuck against a wall. When somewhere genuinely can't be reached on
  foot, it stops, faces the target, tells you how far short it stopped, and
  suggests using the beacon.
- **Elevation cues.** Scanner and waypoint announcements now tell you when a
  target is above or below you (for example, "3 metres up"), so multi-level
  areas are easier to navigate.
- **Edit and delete map notes.** In the map's Notes list, press Enter on a note
  to open it: change its text, or delete it (with a confirmation), all narrated
  by the screen reader.
- **Location announcements.** The name of a new area is spoken automatically as
  you enter it. It won't repeat as you move between the cells that make up a
  single city (so you won't hear "Balmora" over and over), and it stays quiet
  when you first load a save.
- **Reading the journal.** Open the journal to hear your most recent entries
  read aloud. Use Up and Down to turn between two-page spreads, Left and Right
  to move one page at a time, and R to reread the current page.
- **Browsing topics and quests.** From the journal, press T to browse topics
  (pick a letter, then a topic) or Q to browse your active quests. Tab and
  Shift+Tab cycle between the Topics, Active Quests, and All Quests tabs. Press
  Enter on a topic or quest to read its entries, and Backspace or Escape to step
  back out. Completed quests are announced as "completed" in the All Quests tab.

## 2026-06-05

- **Spells (magic) window** is now screen-reader accessible, including reading
  out your active magic effects.
- **Inventory window** is now screen-reader accessible.
- **Dialogue topics.** Jump to the previous or next topic you haven't fully
  explored yet.
- **Object scanner** can now search by name to filter what it finds, and scans
  all nearby areas at once while keeping your selection as you cross between
  them.
- **Fix:** Faction and Birthsign lines now show reliably on the character sheet.

## 2026-06-04

- **Character stats window** is now screen-reader accessible.
- **Container window** is now screen-reader accessible.
- **Fix:** Keyboard key-rebinding now works in the options menu.
- **Fix:** Dialogue status notifications are queued instead of cutting each
  other off.

## 2026-06-03

- **Dialogue window** is now screen-reader accessible, including persuasion,
  training, and travel services.
- **Book and scroll windows** are now screen-reader accessible.
- **Object scanner improvements:**
  - New Items and Activators categories.
  - Subcategories via Shift+PageUp/PageDown.
  - Activate the selected target with Space.
  - Audio beacon to home in on a target by ear.
  - Navigation aids for orientation and telling apart similarly-named objects.
  - Non-interactable objects are filtered out.
  - Item ownership / "stolen" info is read out when full help is enabled.

## 2026-06-02

- **Character creation** is now screen-reader friendly throughout: pick-class,
  class quiz and result, custom class creation, birthsign, and the
  review/summary screen.
- **Reread support.** Press R to repeat the last announcement.
- **Text-editing feedback** for typing in text fields.
- Framework support for expandable submenus.

## 2026-06-01

- **Settings window** and **race selection screen** are now screen-reader
  friendly.
- Reusable screen-reader UI framework extracted to build the rest of the mod on.
- **Fix:** Auto-walk no longer cancels when pressing Space.

## 2026-05-30

- **Initial screen reader mod for OpenMW**, starting with the Options/Settings
  menu.
