# Universe Simulator

A procedural space simulator: an endless universe of galaxies, stars, planetary
systems and explorable planets, all generated from a single seed. Planetary
systems are simulated with real N-body gravity instead of fixed orbital rails.

Nothing in it is a real astronomical object; everything comes from the seed.

![A thunderstorm grows, spreads its anvil and fades](docs/storm.gif)

*An hour and a half in the life of a thunderstorm: a tower wells up, hits the
ceiling of the weather, opens into an anvil, rains, and falls apart.*

![A front crosses the sea, from sunrise to sunset, seen from orbit](docs/front.gif)

*A day over the sea from 600 km up: the sun rises on a front, which wanders on,
loses clouds at its edge and gains others, and sets on it.*

![From space down into the clouds of a ringed giant](docs/approach.gif)

*From 150,000 km away down to the cloud tops of a ringed giant. The clouds that make its
bands are the ones one arrives at.*

| | |
|---|---|
| ![Cumulus clouds forming and dissolving](docs/cumulus.gif) Fair weather cumulus over forty minutes | ![A tornado under its storm](docs/tornado.gif) A tornado under its parent storm |
| ![The same hills through the seasons](docs/seasons.gif) The same hills through a year | ![Fog in the valleys at dawn](docs/fog.jpg) Fog in the valleys at dawn |
| ![Lightning at night](docs/lightning.jpg) Lightning lights its storm, the sea and the air | ![Cumulus over the sea](docs/clouds.jpg) Cumulus over the sea, tufts of altocumulus above |
| ![The home planet from space](docs/planet.jpg) The home planet | ![Mountains in autumn](docs/autumn.jpg) Autumn in the lee of a mountain range |
| ![A coast from orbit](docs/orbit.jpg) A coast in autumn from 350 km up: cumulus above their shadows, plumes of ice, first snow | ![Clouds from the edge of space](docs/stratosphere.jpg) From 30 km up, at the edge of space |
| ![The home planet and its moon through a long lens](docs/moon.jpg) The home planet and its moon through a long lens | ![A volcanic moon before its giant](docs/volcanicmoon.jpg) A volcanic moon and the giant whose tides knead it |
| ![A giant and its rings](docs/giant.jpg) A giant behind its rings, its bands folded by their jets | ![A white oval on a giant](docs/oval.jpg) A white oval winds up the clouds around it |
| ![Cyclones round the pole of a gas giant](docs/poles.jpg) Cyclones crowd round the pole of the same giant | ![Between the cloud decks of a gas giant](docs/giantdeep.jpg) In its sky, between the upper clouds and the lower ones |
| ![An ice moon hides part of its giant](docs/icemoon.jpg) An ice moon hides part of its giant, whose rings are seen edge on | ![The orbits of the moons of a giant](docs/moons.jpg) The system view: the moons a giant has caught, on their tilted orbits |
| ![A black hole and its accretion disk](docs/blackhole.jpg) A black hole bends the light of its own disk | ![A cold desert world](docs/desert.jpg) A cold desert world with seasonal frost |
| ![A spiral galaxy](docs/galaxy.jpg) A spiral galaxy | ![A river delta](docs/delta.jpg) A river ends in a bird's-foot delta |
| ![A comet with its dust and ion tails](docs/comet.jpg) A comet near its star: dust, ions, and a green coma | ![A cratered asteroid](docs/asteroid.jpg) An asteroid 330 km across |
| ![Evening over the clouds of a giant](docs/giantevening.jpg) Evening on the giant: only the lid of a thunderstorm still sees the sun | ![Methane rain](docs/methane.jpg) Methane rain on a hydrocarbon world |

![A thunderstorm in the sky of a gas giant](docs/giantstorm.gif)

*Six and a half hours in the sky of the ringed giant: a thunderstorm a hundred kilometres high
wells up from the depths, spreads out under the calm air above and catches the last light.*

![A great storm breaks out on a ringed giant and fills its belt](docs/outbreak.gif)

*A great storm breaks out on a ringed giant. In a month, a picture for every turn of the
storm, its wake wraps a good part of the planet, while ovals drift by to both sides.*

![Over the clouds of the great storm](docs/greatstorm.jpg)

*The same storm from a few hundred kilometres above it.*

All of these are taken in the program with seed 1, most of them with the
[script commands](#scripting-and-testing) below.

## Building

Requirements: a C++20 compiler, CMake ≥ 3.20, Ninja (or Make), SDL3, libepoxy,
glm and an OpenGL 4.3 driver (with `GL_ARB_clip_control`, standard on current
Mesa and proprietary drivers). Dear ImGui and stb_image_write are vendored in
`third_party/`.

On Arch Linux:

```sh
sudo pacman -S cmake ninja sdl3 libepoxy glm
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
ninja -C build
./build/universe --seed 1
```

Shaders are loaded at run time from `shaders/` (next to the binary, one level
up, or the source tree; override with `UNIVERSE_SHADER_DIR`). F5 reloads them.

### Command line

```
universe [--seed S] [--size WxH] [--fullscreen] [--script FILE]
```

The seed may be any text or number; the same seed always produces the same
universe. It can also be changed at run time in the settings window (F2).

## Controls

| Input | Action |
|---|---|
| Left drag | Look around (the sky follows the mouse) |
| Right drag | Orbit around the selected object (looks around when nothing is selected or in ship mode) |
| Left click | Select a galaxy, star, planet or moon (double click: go to it) |
| W A S D, R F | Move forward/left/back/right, up/down |
| Q / E | Roll |
| Mouse wheel | Flying speed, which nothing else changes (with Shift held: ten times per step) |
| G | Fly to the selection |
| C | Point the camera at the selection |
| V | System view: a map of planets, moons, asteroids, comets and their orbits, to scale |
| M | Map of the selected or nearest rocky world |
| H | Return home |
| Space | Pause / resume time |
| `,` / `.` / `/` | Slow down / speed up / reset time warp |
| Backspace | Reverse time |
| N | Newtonian ship mode: the camera becomes a spacecraft under gravity |
| K | Enter a circular orbit around the nearest body (enables ship mode) |
| Z / X | Zoom in / out |
| O / L | Orbit lines / names in the sky (off by default) |
| Tab | Hide the interface |
| F1 / F2 | Help / settings (seed, exposure, star and galaxy brightness, bloom, terrain detail, shadows, clouds, FOV) |
| F3 | Cycle terrain debug views (moisture, temperature, albedo, normals, height, LOD) |
| F12 | Screenshot |

In ship mode, WASD/RF fire thrusters (the wheel sets thrust in g), and touching
the ground lands the craft, which then rotates with the planet.

The selection panel's *Gravity sandbox* lets you change a body's mass or speed,
or throw a rogue giant through the system and watch the orbits respond.

## The system view

V opens a map of the whole star system, true to scale, all of it moving with time:
stars, planets, moons, comets and every asteroid, where you are, and the orbits, each
brightest where the body has just been (of the asteroids only the largest in sight and
the one selected show theirs). The mouse works as in the sky. A click selects, a double
click (or G) takes you there; dragging with the left button moves the picture along,
with the right button turns it round the selection. The wheel zooms in on what is under
the cursor, moons come into view close to their planet, and C puts the selection in the
middle. Beside the map stands the list of all there is, small bodies by families.

![The system view](docs/system.jpg)

## Maps

M, or *Map* in the selection panel, opens a flat map of any planet or moon with
solid ground. Drag it, zoom with the wheel, point at a place to read what is
there, double click to go there. Depending on the world it has these views:

| View | Shows |
|---|---|
| Physical | The land as it looks now: vegetation, deserts, snow and sea ice by the season, clouds if wanted |
| Elevation | Heights and depths, with contours |
| Drainage basins | The land that drains to each river mouth, and basins without an outlet |
| Rivers | The twenty longest rivers, each in a colour of its own |
| Temperature, Moisture | Temperature at the moment, by season and time of day, or the mean of the year |
| Climate zones | From tropical forest to ice |
| Tectonic plates | Where they collide and where they part |
| Weather now | Clouds, rain, snow, thunderstorms and wind |

Beside the map are the figures of the world and lists of its longest rivers,
largest basins and largest lakes, by name; a click finds them on the map. Rivers,
names, a grid, day and night, and your own position can be drawn over any view.

The map lives: night sweeps over it with a line where the sun rises and sets and
a mark where it stands overhead, afternoons warm up, clouds and rain move on, and
the snow line comes and goes with the seasons, at any speed of time, on worlds
far away as well. Pointing at a place also tells its local time and its weather.

![The map of a world, half of it in the night](docs/map.jpg)

## What is simulated

**Universe.** Space is divided into cells of a few million light years. Each
cell holds a seeded number of galaxies modulated by a large-scale ridged field,
so galaxies form clusters and filaments with voids between them.

**Galaxies.** Spiral, barred spiral, lenticular, elliptical and irregular
galaxies are defined by analytic density models: an exponential disk, Sérsic
bulge, bar, and logarithmic spiral arms with spurs, flocculent structure, star
forming knots, HII regions and filamentary dust lanes. The model is baked into
a 3D texture on the GPU and ray marched, both from outside and as the sky
background from inside (a cached cube map). Far galaxies are drawn as projected
sprites.

**Stars.** Stars are generated on demand in sectors around the camera, split
into luminosity classes (M dwarfs and white dwarfs up to O stars and
supergiants). Rarer, brighter classes use larger sectors loaded to larger
distances, so the sky is complete to a roughly constant apparent brightness.
Star density follows the galaxy model, with young blue stars concentrated in
the spiral arms.

**Planetary systems.** Approaching a star generates its system: companion
stars, planets (rocky inside the frost line, gas and ice giants beyond), moons,
rings, and a classification into Earth-like, ocean, desert, ice, barren,
volcanic, lava, greenhouse, hydrocarbon, gas giant and ice giant worlds. The
system is then integrated with a 4th-order symplectic (Yoshida) N-body
integrator. Every body attracts every other. Collisions merge bodies, conserving
momentum.

Nothing holds an orbit in place but gravity, so all of them start where they last:

- Planets keep eight to eleven of their common Hill radii apart. In some systems
  they go round in step, in chains of 3:2, 4:3 and 2:1, with the phases that keep
  them from ever meeting at the wrong place. Beside a second star, or around
  two, they stay within the limits of Holman and Wiegert.
- Giants have up to ten larger moons, often some in step like Io, Europa and
  Ganymede, small ones that herd the rings or share the orbit of a larger one, and
  dozens of captured ones. Most of the larger rocky worlds have a moon, a few have two.
- Moons feel the bulge of their planet. Close to it they circle in the plane of its
  equator, farther out in the plane of its own orbit, and none is put where, round
  a planet lying on its side, neither would hold it.

The panel says which bodies are in step with which.

**Asteroids, small moons and comets.** Giants have caught swarms of irregular
moons, on far, tilted orbits that mostly go the wrong way round (which holds on to
twice the distance), in families that were one body once. Where a giant kept a planet from
forming there is a belt, with gaps at the orbits in step with the giant, others
share its orbit sixty degrees ahead of it and behind, and beyond the last planet
lies a belt of ice. That can make some four thousand asteroids in one system, and
each is a body like all others, as are the strays among the planets and the comets: it
feels the gravity of everything heavy, can be thrown out of the system or hit a planet,
and can be visited and walked on. They are too light to pull back. Below some 300 km
across gravity cannot round a body: they are stretched, dented by great craters,
sometimes two lumps stuck together, and some tumble.

A comet sleeps until sunlight boils off its ice. Then jets rise from weak spots of
its crust where the sun shines on them, a coma spreads around it, dust first and the
green glow of gas beyond, and two tails grow. The dust tail is made of some two
thousand puffs, each of grains of one size let go at one time: light pushes on them
the harder the smaller they are, so each follows an orbit of its own, and together
they bend away behind the comet. The ion tail blows straight away from the star
with the stellar wind, in rays and waves. Both can be seen in the night sky of a
planet when a comet comes by.

**Black holes and neutron stars.** Some massive stars have left a remnant
behind, and most galaxies hold a supermassive black hole at the centre. The
settings window (F2) has buttons that fly to the nearest of each. Close to one,
every pixel's light ray is integrated through the curved spacetime of a
spinning (Kerr) black hole, so all of these come out of the geometry rather
than being painted on:

- the shadow, flattened on one side by the spin, and the photon ring around it
- the sky behind, bent, magnified, mirrored and repeated in Einstein rings
- the far side of the accretion disk, lifted into view above and below the hole

The disk follows the relativistic thin-disk model (Page and Thorne): its inner
edge lies at the last stable orbit, its temperature comes from the mass, spin
and feeding rate, and its gas orbits at the right speed, shearing hot spots and
spiral streaks as time runs. Its light is shifted and beamed by its motion and
by gravity, so the approaching side is brighter and bluer. Many remnants wander
alone, bare and dark. Others feed on a companion star that fills its Roche
lobe, and some of those launch jets. Neutron stars bend light too, so that more
than half of the surface shows at once, and the faster ones are pulsars with
sweeping beams.

**Planets.** For each rocky body a background job builds a planet-scale cube
map from tectonic plates (mountain belts at convergent boundaries, rifts at
divergent ones), continents and craters. The water level is set from the
planet's ocean fraction. Hydrology then runs:

- priority-flood depression filling, which yields lakes
- flow accumulation
- implicit stream-power erosion, which carves dendritic valley networks
- a climate model: temperature from latitude, elevation and ocean currents, and
  moisture from prevailing winds with rain shadows (cold currents make deserts
  by the sea)

The resulting river network is carved into the terrain. Rivers always run
downhill, meander more on gentle lowland slopes than in steep uplands, vary in
width (with islands and bars in the wide ones), and widen towards the sea.
Runoff depends on the climate: dry country has few rivers, and rivers crossing
deserts lose water on the way.

Every hollow holds a lake whose surface spreads until evaporation balances the
inflow. Lakes in wet climates overflow and drain on. In dry ones the water
never reaches the sill, leaving a salt lake ringed by salt flats, or a salt pan
that only floods now and then. Deserts drain through dry washes (wadis) that
run only after rare storms, often out onto those pans. Mountains catch more
rain and snow than the lowlands around them.

Rivers end in every way real ones do:

- at the sea, in estuaries or in deltas, depending on how much sediment the
  river carries against the waves and tides. Deltas can be lobate,
  bird's-foot, wave-dominated cusps, or tidal mazes of channels and islands.
- in lakes, with lake deltas, including salt lakes without an outlet
- on salt pans
- in inland deltas, where a big river spreads into marsh and pools and
  evaporates
- by drying up, as a losing stream that narrows into a dry wash
- underground, through a sinkhole in limestone (karst) country. The river runs
  on beneath a dry valley and comes back up at a spring, and dolines pit the
  land around it.
- by joining another river

On top of that, every planet gets its own geology mix, and regional fields vary
it from place to place: plains that range from nearly flat to tall hill
country, tablelands bounded by escarpments (sheer cliffs or gentle scarps, with
gullies and talus aprons), stepped strata and mesas in dry country, volcanic
cones (steep stratovolcanoes and broad shields, with summit craters, some
rising from the sea as islands), and on desert worlds dunes. Rivers cut
canyons where they cross tablelands. The surface is a cube-sphere quadtree whose chunks
are generated on the GPU with compute shaders, adding fractal detail down to
about a metre.

The noise and terrain functions are shared verbatim between GLSL and C++, so
the CPU knows the exact ground height for collisions and altitude. Shading
covers:

- biomes and vegetation
- snow and ice caps
- sea ice
- water with Fresnel reflection and sun glint
- glowing lava
- shadows of mountains and clouds, with soft edges that widen with distance

**Atmospheres and weather.** Rayleigh, Mie and ozone-like absorption are
computed per planet from composition, pressure and gravity. A precomputed
transmittance table drives sunsets and aerial perspective. Weather evolves over
time from zonal wind bands, mid-latitude cyclones and tropical storms, and the
window at the top left names what is overhead.

- *Clouds* are volumes one can fly through: stratus, stratocumulus, fair
  weather and towering cumulus, nimbostratus, and cumulonimbus with anvils and
  mammatus. Above them float altostratus and altocumulus, lens-shaped clouds
  in the lee of mountains, and cirrus, cirrocumulus and cirrostratus, whose ice
  crystals draw a 22° halo and sundogs around the sun. Fly up to one of these and it
  has depth as well: swells of fog, domed lumps, fibres of falling ice.
- *They live.* A cumulus wells up, stands dense and hard-edged, then thins, frays
  and is gone, all in some twenty minutes, while others form beside it.
  Thunderstorms take an hour or two at most: a cauliflower tower that opens into an
  anvil under the ceiling of the weather, with a dome where the updraught shoots
  through, rain and lightning below, and at last only the anvil, drifting off.
  The interface tells which stage the storms around are in.
- *So do the others,* each at its own pace. The heaps of altocumulus form and dissolve
  within some twenty minutes, ripples of ice in less, and the banks they lie in over
  hours, all carried by the stronger winds of their heights. A lens over a mountain
  swells when damp air passes through it. Sheets of low cloud thicken through the night
  and burn off by the afternoon; heaps over land sink back after sunset.
- *Their light is traced.* The bodies of all clouds around the camera are kept in a
  grid that drifts with the wind. From every cell of it, rays look for the sun and the
  sky through all the cloud on the way, so tops shine, bases are dark, and a storm
  stands in its own shadow. The rays of the picture then carve the billows.
- *Lightning* is a light like the sun. Rays from each flash light the cloud it is in
  from inside, and those around it, with their shadows; a bolt also lights the
  ground, the rain and the bases above, and glitters on water. The air scatters it
  too (Rayleigh and haze), so at night the sky flashes blue around it.
- *From orbit* one sees the same clouds in the same places as from below, and they still
  have depth: up to some two thousand kilometres away, rays find the tops of the
  clouds and look for the sun from there, so decks show their cells and folds, towers
  their lit and shaded sides, thin cloud is dim and thick cloud shines, and all of
  them cast shadows on land and sea. Only farther out, where a cloud is no higher
  than a pixel or two, a sheet of the same patterns takes over. What gets too small to be
  told apart stays as the haze it is on average, instead of vanishing or turning into specks.
- *What falls depends on the cloud.* Small cumulus stays dry, stratus gives a
  drizzle at most, a deep closed sheet (nimbostratus) steady rain, and showers
  take towering cumulus or a thunderstorm; in the cold, less will do.
- *Rain, snow and hail* fall on the wind and hang below their clouds as shafts.
  Drops splash on the ground and throw up crowns, rings and spray on water,
  snow settles where it is cold enough, and hailstones bounce on land and
  plunge into water.
- *Tornadoes* hang from the strongest thunderstorms over warm, fairly flat
  land, *waterspouts* from towering clouds over warm water, and *dust devils*
  rise from hot, dry ground in the sun. Each has a likelihood that follows from
  the weather of the place; for the first two the interface shows it as an
  hourly risk. Most tornadoes are weak, few are violent, and each lasts some 10
  to 20 minutes.
- *Air masses.* The weather map follows the air that reaches each place for some
  900 km upwind. It takes on heat and vapour from the seas, lakes and land it
  crosses. Mountains lift it: it cools, condenses, and rains or snows on the
  windward side, then sinks behind them warm and dry (foehn, rain shadows).
  Cold air over warm water breeds showers, also downwind of big lakes; warm air
  over cold water turns into low cloud and fog.
- *Around the camera*, relief a kilometre fine shapes the clouds: they bank up
  against slopes, cap summits and stand in waves in the lee, high peaks rise
  out of them, and fog fills the valleys on calm, clear, damp nights until the
  sun burns it off. Wind quickens over crests, turns along valleys, and
  breathes up the slopes by day and down them at night.
- *Seas* have warm and cold currents along their coasts. Tropical storms grow
  over water above 26 °C and die over land and cold water; the depressions of
  the middle latitudes are deeper over water and in winter.
- *Seasons* follow from the tilt of the axis and the orbit. Land warms and cools
  within weeks of the sun, lakes later, the sea months later and much less.
  Rain belts and storm seasons move with them, snow and ice advance and
  retreat, woods turn colour and shed their leaves, and grass bleaches in the
  cold or dry season. The interface shows the season, the humidity and the
  temperature of the water.
- *Shadows* are cast by mountains, crater walls and clouds, in the air as well
  as on the ground, so that hazy air shows shafts of light. Moons and planets
  eclipse each other's sun.

Other worlds have weather of their own, and it changes with time as well:

- *Deserts:* a dust storm starts somewhere, grows for days and settles again; now and
  then one runs away and hides the whole planet for weeks.
- *Hydrocarbon worlds:* methane rain in fat, slow drops.
- *Greenhouse worlds:* a closed deck that races round the planet in days. Its dark
  markings trail into a sideways Y that comes and goes over weeks, cells boil up where
  the sun beats down, and a double eye turns over each pole.
- *Gas giants:* bands sheared by their jets that curl round great ovals, which rock,
  shrink and grow, and pale and redden over the years. Lesser ovals form and fade
  within months. Thunderstorms burst out for days, and every few years a great one,
  whose wake fills its belt all round the planet. Whole belts fade and return. Round
  the poles cyclones wind up the clouds around them and jostle each other, or a
  six-sided jet runs; there are aurorae, and lightning where it boils up.
- *Ice giants:* streaks of methane ice that last a day or two, dark spots that drift
  towards the equator and fall apart within some years, and a bright hood over the
  pole that has summer.
- *The sky of a giant:* the clouds seen from space are the same that one flies into.
  There is no ground. One flies down between banks and towers of cloud, through the gaps
  in them to a dim world between two decks, and into the brown murk of the lower one,
  where it gets no deeper than some hundred kilometres under the level of 1 bar. Bright
  zones are high closed cloud, in the dark belts one looks down on what lies below.
  Thunderstorms taller than any mountain well up, spread into anvils a thousand
  kilometres long, throw their shadows on the clouds beneath and fall apart within half
  a day; by night their own lightning shows them, and the light of the rings. One drifts
  with the wind there, and the panel tells height, pressure, temperature and the nearest
  storm.

**Rendering.** All positions use 64-bit integer cells plus double offsets, so
precision holds from intergalactic distances to standing on a planet. Rendering
is camera-relative with an infinite reversed-Z depth buffer, HDR with
auto-exposure (luminance metering plus incident-light metering near stars),
bloom and filmic tone mapping.

## Scripting and testing

`--script FILE` runs commands, one per line, one per frame unless
`wait N` pauses for N frames. Useful commands:

```
seed S                    home                      shot file.png
wait N                    warp X                    pause
galaxyview D ELEV         galpos X Y Z              look YAW PITCH
body I DIST LAT LON       dayview I DIST            surface I ALT LAT LON PITCH
daysurface I ALT DLAT DLON PITCH                    landview I ALT PITCH
peakview I ALT PITCH      riverview I RANK ALT PITCH
select I                  nearstar K                goto / wait_travel
ship                      circularize               info
debug N                   ui 0|1                    quit
lod PIXELS                bodyframe I X Y Z QW QX QY QZ
feature I KIND DIST ALT PITCH  (KIND: volcano, cliff, terrace, flat, hilly)
riverend I KIND RANK ALT PITCH [BACK]
          (KIND: estuary, delta, birdsfoot, cuspate, tidal, lakedelta, saltlake,
           saltpan, inland, dry, sinkhole; largest first, in daylight if any)
fly X Y Z FRAMES          (hold movement keys: x right, y up, z back)
advance SECONDS           (jump ahead in time)          time SECONDS   (go to that moment)
speed M/S                 (how fast one flies, like turning the wheel; 1000 km/s at first)
ready I                   (wait until the maps of a nearby planet are made)
lowsun I ELEV ALT PITCH HEADING                     shadows 0..3
cloudview I KIND DIST ALT PITCH
          (KIND: cloud, overcast, rain, snow, storm, shafts, stratus, stratocumulus,
           towering, anvil, altostratus, altocumulus, cirrus, veil, ripples, dust)
highclouds 0|1            fineclouds 0|1            findsnow I ALT PITCH [TRIES]
season I PHASE            (go on to a time of the year: 0 northern spring, 0.25 summer, ...)
oroview I KIND DIST ALT PITCH
          (KIND: windward, lee, peak, fog, lake, woods)
airstats I                (log how the weather differs with what the air has crossed)
storm DIST AGE [POWER]    (a thunderstorm ahead at that point of its life, 0..1)
stormaim DIST ALT PITCH   (stand that far from the best of the storms around)
twister tornado|spout|devil|none DIST EF            (one ahead of the camera)
findtwister I tornado|spout|devil DIST ALT [TRIES]  (one the weather brought)
compact bh|ns|centre K [disk|jet|bare]              (K-th nearest remnant)
compactview I DIST ELEV AZIMUTH                     (DIST in units of GM/c²)
findworld KIND K          (KIND: titan, venus, desert, ice, lava, volcanic, ocean,
                           gasgiant, icegiant)
found COMMAND             (every @ becomes the body findworld came upon)
noon I LAT LON            (go on to when the sun stands highest there)
flicker FRAMES LABEL [MAP.png]                      (does the picture hold still? see below)
seams I [N]               (do the terrain chunks on screen meet along their edges?)
riverlevels I [SAMPLES]   (does the water of the rivers stand above the land beside it?)
system on|off|whole       (the system view)
system focus I [SPAN] | system tilt YAW PITCH
findsmall KIND K          (KIND: moon, inner, belt, trojan, stray, distant, comet, longcomet;
                           the K-th largest here; `found COMMAND` then puts its index for every @)
cometview I KM ANGLE ROLL (look at a comet from so far; 0: from the star's side, 90: from the side)
skyview I TARGET ALT [ELEV]                         (stand where the target is up in the night)
labels 0|1                orbits 0|1
map I VIEW [ZOOM LAT LON] | map off                 (VIEW: 0 physical, 1 elevation, 2 basins,
                           3 rivers, 4 temperature, 5 moisture, 6 climate, 7 plates, 8 weather)
cursor X Y [click|double|wheel N|left DX DY|right DX DY]
                          (point at something in the window, click, turn the wheel, or drag)
key NAME                  (press a key: `key V`, `key Escape`)
state                     (what is open, selected and going on, into the log)
passes FRAMES LABEL       (how long each drawing pass takes, on average)
shaders DIR               (go on with the shaders of another directory, to compare the same
                           picture; best after `pause`)
giantview I oval|outbreak K RADII                   (over the K-th of the storms of a giant by day)
giantstorm I AGE DIST ALT PITCH [TURN]              (before a thunderstorm in the sky of a giant at that
                           point of its life, 0..1; below 0: by night; TURN: degrees from the sun)
giantstorm again          (the same one from the same side, some time later)
lowview I K RADII         (over the K-th strongest low of a world with weather by day; from 5 on:
                           tropical storms)
pairview I J RADII [ASIDE]                          (past one body at another, both in sunlight)
dustview I RADII          (over a dust storm of a desert world, when there is one)
listen FILE [SECONDS]     (take further lines from a file as soon as it is there, again and
                           again, until none has come for so long: to steer a running game)
env NAME [VALUE]          (set or clear one of the environment variables below on the way)
validate I                (is the terrain on screen the same as the CPU computes?)
groundmap I LAT LON KM FILE.png                     (the ground there from above; explains its
                           sharpest jumps in the log)
```

`clouddrift I` logs how far the patterns of a planet's clouds have drifted by now, and
with those 33 numbers after it sets them: with `time` and `bodyframe` one gets the very
same clouds again.

`shot` writes PNG, or uncompressed PPM when the name ends in `.ppm` (handy for
diffing consecutive frames). `bodyframe` places the camera at an exact position
and rotation in a body's rotating frame, to reproduce a view.

Body indices are those printed by `info`.

`tests/flicker.sh` looks for flicker by itself. It visits the places listed in
`tests/flicker.txt` in real time, where nothing should change quickly, and has the
game watch its own picture with the `flicker` command. For each place it prints OK
or FAIL with what is wrong, where, when, and what the renderer had renewed in that
frame: parts that *jump* from one frame to the next, that *tremble* all the time, that
change smoothly but too fast (*rush*; drifting clouds do not count), or that show a
*mesh* repeating every few pixels. Failures leave a map of the trouble spots in
`build/flicker`. With numpy and ffmpeg around, `tests/weave.py` also looks at a picture of each place
for patterns that repeat, such as the tiles of a noise. `tests/flicker.sh ab` runs only the parts a and b of the list; using
the keyboard or mouse in the window makes a result invalid. There is no lightning during
the test: that is meant to be sudden.

A few environment variables help with testing: `PROFILE=1` logs the GPU time of
each pass, `FORCE_PRECIP=rain|snow` and `FORCE_HAIL=MM` bring on precipitation
anywhere, `FORCE_FOG=0..1` sets the fog, `NO_OROGRAPHY=1` leaves land, water and
seasons out of the weather, `NO_STORMS=1` leaves out single thunderstorms, and
`NO_HAZE_GRID=1` marches the haze per pixel instead of through the grid.
`FORCE_FLASH=KM` throws a bolt so far ahead every 1.5 s, `HOLD_FLASH=1` keeps flashes at
full strength while they last, and `NO_LIGHTNING=1` leaves them out.
`CLOUD_BLOCK=2..4` fixes how many pixels squared share one ray through the clouds
each frame (3, and 4 where they take long), and `NO_HIDING=1` colours the ground
even where the clouds hide it.

## Layout

```
src/core       math (BigPos), RNG, noise, thread pool
src/universe   galaxies, universe cells, star sectors, names
src/system     bodies, system generation, N-body integration, small bodies, compact
               remnants
src/planet     macro (climate/hydrology) generation, weather, shared noise bindings
src/render     renderer, galaxies, stars, system bodies, black holes, planet
               terrain/atmosphere
src/app        window, camera, navigation, UI, maps, scripting
shaders        GLSL (shaders/common/*.glsl are also compiled as C++)
tests          flicker test
```

## License

Copyright (C) 2026 Mintsuki

This program is free software: you can redistribute it and/or modify it under the
terms of the GNU General Public License as published by the Free Software Foundation,
either version 3 of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful, but WITHOUT ANY
WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A
PARTICULAR PURPOSE. See the GNU General Public License for more details: its text is
in [LICENSE](LICENSE).

`SPDX-License-Identifier: GPL-3.0-or-later`

The libraries in `third_party` keep their own licenses: Dear ImGui is under the MIT
license ([its text](third_party/imgui/LICENSE.txt)), stb_image_write under the MIT
license or in the public domain, as one prefers (text at the end of the file).
