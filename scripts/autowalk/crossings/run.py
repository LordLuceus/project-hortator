"""Exercise individual crossing decisions in isolated, silent OpenMW profiles."""

import argparse
import csv
from dataclasses import dataclass, replace
import json
import math
import re
import struct
from pathlib import Path
import sys
import tempfile

BASE = Path(__file__).resolve().parent
sys.path.insert(0, str(BASE.parents[1]))
from autowalk.collision.run import fixture, options, trace_summary, unconfirmed_swim
from test_autowalk import DEFAULT_ENGINE, ROOT, prompt_change, read_route, run_route


@dataclass(frozen=True)
class Case:
    route: str
    effect: str = ""
    choices: tuple = ("confirm",)
    result: str = "pass"
    jumps: int = 0
    obstruct: bool = False
    walk: bool = False
    burden: int = 0
    start: tuple = ()
    target: tuple = ()
    fatigue: int = 200
    short_breath: bool = False
    query_nodes: int = 0
    tiles: int = 0
    wait_tiles: int = 0
    dry: bool = False
    calm_npcs: bool = False
    pier: int = 0
    duration: int = 0
    swimmer: tuple = ()
    intercept: bool = False
    bystander: tuple = ()
    health: int = 0
    warning: str = ""
    speed: int = 100
    expect_drowning: bool = False


CASES = {
    "broadsword": Case("broken-broadsword", walk=True, calm_npcs=True),
    "broadsword-short": Case("broken-broadsword", "WaterBreathing", duration=12, walk=True, calm_npcs=True),
    "broadsword-partial": Case("broken-broadsword", "WaterBreathing", duration=70, walk=True, calm_npcs=True),
    "broadsword-long": Case("broken-broadsword", "WaterBreathing", duration=180, walk=True, calm_npcs=True),
    "broadsword-swimmer": Case("broken-broadsword", walk=True, calm_npcs=True, swimmer=(39955, -145025)),
    "para-ad-swimmer": Case("para-ad", calm_npcs=True, swimmer=(40889, -380201)),
    "broadsword-intercept": Case("broken-broadsword", walk=True, calm_npcs=True,
                                 swimmer=(39955, -145025), intercept=True),
    "para-ad-intercept": Case("para-ad", calm_npcs=True, swimmer=(40889, -380201), intercept=True),
    "broadsword-cancel": Case("broken-broadsword", choices=("cancel",), result="cancelled", walk=True),
    "broadsword-hill": Case("broken-broadsword", walk=True, calm_npcs=True, start=(36666.1, -147325, 120.68)),
    "para-ad-interrupt": Case("para-ad", choices=("confirm", "interrupt"), result="cancelled",
                              calm_npcs=True, warning="drown"),
    "para-ad-short": Case("para-ad", "WaterBreathing", duration=12, calm_npcs=True, warning="drown"),
    "para-ad-partial": Case("para-ad", "WaterBreathing", duration=25, calm_npcs=True),
    "para-ad-long": Case("para-ad", "WaterBreathing", duration=180, calm_npcs=True),
    "para-ad-return-risk": Case("para-ad", health=4, calm_npcs=True, warning="likely to drown on the way back"),
    "para-ad-loaded": Case("para-ad", walk=True, speed=35, burden=45, calm_npcs=True, expect_drowning=True,
                           warning="likely to drown before reaching"),
    "para-ad-drown": Case("para-ad", short_breath=True, walk=True, calm_npcs=True, health=8, result="death",
                          warning="drown before reaching"),
    "high-delay": Case("high", "long", ("long-delay", "confirm"), result="death", health=10, duration=22),
    "high-delay-cancel": Case("high", "long", ("delay", "cancel"), result="cancelled", health=10, duration=15),
    "isolated": Case("isolated", choices=("confirm",), result="stopped", warning="This crossing only"),
    "isolated-direct": Case("isolated", choices=("direct", "confirm"), health=8, result="death",
                            warning="fall is likely to kill"),
    "choice-lethal": Case("choice-lava", choices=("direct", "confirm"), health=4, result="death",
                           warning="ground is likely to kill"),
    "choice-around": Case("choice-lava", choices=("direct", "walk-around"), health=4, dry=True,
                           warning="ground is likely to kill"),
    "detour-direct": Case("detour", choices=("direct", "cancel"), result="cancelled", warning="This crossing only"),
    "detour-direct-go": Case("detour", choices=("direct", "confirm"), result="stopped", warning="This crossing only"),
    "high-lethal": Case("high", health=10, result="death", warning="fall is likely to kill"),
    "high-cancel": Case("high", choices=("cancel",), health=10, result="cancelled", warning="fall is likely to kill"),
    "high-interrupt": Case("high", choices=("confirm", "interrupt"), health=10, result="death",
                           warning="fall is likely to kill"),
    "high-protected": Case("high", "SlowFall", health=10),
    "high-covered": Case("high", "long", duration=12, health=10),
    "high-expires-early": Case("high", "Levitate", duration=3, warning="Levitation may end"),
    "high-expire": Case("high", "long", duration=4, health=10, result="death", warning="fall is likely to kill"),
    "high-jump-expire": Case("high", "Jump", duration=3, health=10, result="death", warning="fall is likely to kill"),
    "high-fly-expire": Case("high", "Levitate", duration=5, warning="Levitation may end"),
    "high-fly-lethal": Case("high", "Levitate", duration=5, health=5, result="death", warning="Levitation may end"),
    # Keep the entire arrival tolerance underwater after flight ends.
    "dive-fly-expire": Case("dive", "Levitate", duration=5, warning="Levitation may end",
                            target=(36100, -75532, -240)),
    "tower-lethal": Case("ebon-pearl", health=8, jumps=1, result="death", warning="fall is likely to kill"),
    "tower-lethal-cancel": Case("ebon-pearl", choices=("cancel",), health=8, result="cancelled",
                         warning="fall is likely to kill"),
    "lava-lethal": Case("lava-contact", health=4, result="death", warning="ground is likely to kill"),
    "lava-landing": Case("lava-landing", choices=("direct", "confirm"), health=4, result="death",
                         warning="one second on the ground"),
    "lava-landing-cancel": Case("lava-landing", choices=("direct", "cancel"), result="cancelled",
                                warning="stops on Lava"),
    "lava-end": Case("lava-end", choices=("direct", "confirm"), result="stopped", warning="stops on Lava"),
    "lava-end-cancel": Case("lava-end", choices=("cancel",), result="cancelled", warning="stops on Lava"),
    "lava-cancel": Case("lava-contact", choices=("cancel",), health=4, result="cancelled",
                         warning="ground is likely to kill"),
    "island-collapse": Case("vivec-island", "collapse", fatigue=1, health=3, result="death", warning="exhausted"),
    "island-exhausted": Case("vivec-island", fatigue=1, choices=("cancel",), result="cancelled", warning="exhausted"),
    "island-exhausted-go": Case("vivec-island", fatigue=1, warning="exhausted"),
    "slip": Case("slip", result="safe-stop"),
    "attack": Case("attack", "attack", ("confirm", "confirm"), walk=True),
    "attack-cancel": Case("attack", "attack", ("confirm", "cancel"), result="cancelled", walk=True),
    "tall-terraces": Case("tall-terraces", choices=("confirm", "cancel"), result="cancelled", health=12,
                          warning="Together, these falls"),
    "tall-terraces-lethal": Case("tall-terraces", choices=("confirm", "confirm"), result="death", health=12,
                                 warning="Together, these falls"),
    "tall-terraces-protected": Case("tall-terraces", "SlowFall", ("confirm", "confirm"), health=12),
    "tall-terraces-timed": Case("tall-terraces", "long", ("confirm", "confirm"), health=5, duration=45),
    "tall-terraces-delay": Case("tall-terraces", "long", ("long-delay", "cancel"), result="cancelled",
                                health=5, duration=38),
    "tall-terraces-delay-first": Case("tall-terraces", "long", ("long-delay", "confirm", "cancel"),
                                      result="cancelled", health=5, duration=38),
    "tall-terraces-expire": Case("tall-terraces", "Jump", ("confirm", "confirm"), result="death", health=12,
                                 duration=3, warning="Together, these falls"),
    # Uphill returns found by the exploration runner. No intermediate
    # points, approvals or jumps. All must stay dry all the way.
    "buckmoth": Case("buckmoth", choices=(), dry=True),
    "sorkvild": Case("sorkvild", choices=(), dry=True, query_nodes=128),
    "marog": Case("marog", choices=(), dry=True),
    "bthuangthuv": Case("bthuangthuv", choices=(), dry=True),
    "milk": Case("milk", choices=(), dry=True),
    "akamora": Case("akamora", choices=(), dry=True),
    # Confirmed on foot from the original door exits, including long
    # switchbacks, gaps in the ground mesh and turns against a hillside.
    "telvannis-houses": Case("telvannis-houses", choices=(), dry=True, calm_npcs=True),
    "chunzefk": Case("chunzefk", choices=(), dry=True, calm_npcs=True),
    "ahinipalit-close": Case("ahinipalit-close", choices=(), dry=True, calm_npcs=True),
    "kothol-foot": Case("kothol-foot", choices=(), dry=True, calm_npcs=True),
    "farusea": Case("farusea", choices=(), dry=True, calm_npcs=True),
    "bapatipi": Case("bapatipi", choices=(), dry=True, calm_npcs=True),
    "shaamishalk-cancel": Case("shaamishalk", choices=("cancel",), result="cancelled", dry=True, calm_npcs=True),
    "hlaalu-cancel": Case("hlaalu-underworks", choices=("cancel",), result="cancelled", dry=True, calm_npcs=True),
    "map-cancel": Case("bapatipi", choices=("map-cancel",), result="cancelled", dry=True,
                       wait_tiles=2, calm_npcs=True),
    "map-hud": Case("helval", choices=("map-hud",), dry=True, wait_tiles=2, calm_npcs=True),
    # Restarts on the slope, between two ledges, and on the last ledge.
    # A decision at the first descent must never carry over to the next.
    "bosara-barracks": Case("bosara-barracks", choices=("confirm", "confirm"), dry=True, calm_npcs=True),
    "bosara-barracks-cancel": Case("bosara-barracks", choices=("confirm", "cancel"), result="cancelled",
                                   dry=True, calm_npcs=True),
    "bosara-barracks-ledge": Case("bosara-barracks", start=(298370, -27309, 1763.69), dry=True, calm_npcs=True),
    "chunzefk-mid": Case("chunzefk-mid", choices=("confirm", "confirm"), dry=True, calm_npcs=True),
    "chunzefk-cancel": Case("chunzefk-mid", choices=("confirm", "cancel"), result="cancelled",
                            dry=True, calm_npcs=True),
    "chunzefk-ledge": Case("chunzefk-mid", start=(193065.391, -134688.312, 2025.587),
                           dry=True, calm_npcs=True),
    "nasinammu": Case("nasinammu", choices=("confirm", "confirm"), dry=True, calm_npcs=True),
    "nasinammu-actor": Case("nasinammu", choices=("confirm", "confirm"), dry=True, calm_npcs=True,
                           bystander=(-82623, -222924, 5038)),
    "ghundabalit-actor": Case("ghundabalit", dry=True, calm_npcs=True, bystander=(-74026, -199164, 1086)),
    "nasinammu-cancel": Case("nasinammu", choices=("confirm", "cancel"), result="cancelled",
                             dry=True, calm_npcs=True),
    "nasinammu-block": Case("nasinammu", choices=("advance",) * 3 + ("confirm",), result="safe-stop",
                            dry=True, calm_npcs=True, obstruct=True),
    "nasinammu-ledge": Case("nasinammu", start=(-83252, -220164, 4150), dry=True, calm_npcs=True),
    "nasinammu-slope": Case("nasinammu", start=(-83268, -220236, 4140), dry=True, calm_npcs=True),
    "massunat": Case("massunat", choices=("confirm", "confirm"), dry=True, jumps=1, calm_npcs=True),
    "massunat-cancel": Case("massunat", choices=("confirm", "cancel"), result="cancelled",
                            dry=True, jumps=1, calm_npcs=True),
    "madas": Case("madas", calm_npcs=True),
    "suran-beach": Case("suran-beach", calm_npcs=True),
    "oran-manor": Case("oran-manor", choices=("confirm", "confirm"), dry=True, jumps=2, calm_npcs=True),
    "oran-manor-cancel": Case("oran-manor", choices=("confirm", "cancel"), result="cancelled",
                              dry=True, jumps=1, calm_npcs=True),
    "tel-mothrivra": Case("tel-mothrivra", choices=("confirm", "confirm"), dry=True, jumps=1, calm_npcs=True),
    "tel-mothrivra-slope": Case("tel-mothrivra", start=(274212, 20709, 1050), dry=True, calm_npcs=True),
    "tel-muthada": Case("tel-muthada", choices=("confirm", "confirm"), dry=True, calm_npcs=True),
    "tel-muthada-cancel": Case("tel-muthada", choices=("confirm", "cancel"), result="cancelled",
                               dry=True, calm_npcs=True),
    "tel-muthada-ledge": Case("tel-muthada", start=(224529, -35773, 5616), dry=True, calm_npcs=True),
    "koranyon": Case("koranyon", dry=True, jumps=1, calm_npcs=True),
    "gorne-railing": Case("gorne-railing", choices=(), result="unreachable", dry=True, calm_npcs=True),
    "koranyon-cancel": Case("koranyon", choices=("cancel",), result="cancelled", dry=True, calm_npcs=True),
    "vas-wreck": Case("vas-wreck", dry=True, calm_npcs=True),
    "vas-cancel": Case("vas-wreck", choices=("cancel",), result="cancelled", dry=True, calm_npcs=True),
    "veri-tomb": Case("veri-tomb", choices=(), dry=True, calm_npcs=True),
    "verenabi": Case("verenabi", choices=(), dry=True, calm_npcs=True),
    "helval": Case("helval", choices=(), dry=True, calm_npcs=True),
    "ald-verya": Case("ald-verya", choices=(), dry=True, calm_npcs=True),
    "vemynal": Case("vemynal", choices=(), dry=True, calm_npcs=True),
    "kaladryon": Case("kaladryon", choices=(), dry=True, calm_npcs=True),
    "ahinipalit": Case("ahinipalit", choices=(), dry=True, calm_npcs=True),
    "vedas": Case("vedas", choices=(), dry=True, calm_npcs=True),
    "thalas": Case("thalas", choices=(), dry=True, calm_npcs=True),
    "rivul-farmhouse": Case("rivul-farmhouse", choices=(), dry=True, calm_npcs=True),
    "pamonibu": Case("pamonibu", choices=(), dry=True, calm_npcs=True),
    "hlorgir": Case("hlorgir", choices=(), dry=True, calm_npcs=True),
    "pagondha": Case("pagondha", choices=(), dry=True, calm_npcs=True),
    "vendro-nelam": Case("vendro-nelam", choices=(), dry=True, calm_npcs=True),
    "chunzefk-rothrilis": Case("chunzefk-rothrilis", choices=(), dry=True, calm_npcs=True),
    "mzungleft": Case("mzungleft", choices=(), dry=True, calm_npcs=True),
    "akafell-armory": Case("akafell-armory", choices=(), dry=True, calm_npcs=True),
    # Dry descents, hillside turns, a wall and the banks of two crossings.
    "hadipasu": Case("hadipasu", choices=(), dry=True, calm_npcs=True),
    "dun-ahhe": Case("dun-ahhe", choices=(), dry=True, calm_npcs=True),
    "addai": Case("addai", choices=(), dry=True, calm_npcs=True),
    "addai-mid": Case("addai-mid", choices=(), dry=True, calm_npcs=True),
    "ald-niripal": Case("ald-niripal", choices=(), dry=True, calm_npcs=True),
    "alt-bosara": Case("alt-bosara", choices=(), dry=True, calm_npcs=True),
    "endrovel": Case("endrovel", choices=(), dry=True, calm_npcs=True),
    "endrovel-mid": Case("endrovel-mid", choices=(), dry=True, calm_npcs=True),
    "necrom-wall": Case("necrom-wall", choices=(), dry=True, calm_npcs=True),
    "rissun": Case("rissun", calm_npcs=True),
    "arano": Case("arano", calm_npcs=True),
    # Further detours found by the longer replay and the shoreline probes.
    "assurbalhet": Case("assurbalhet", choices=(), dry=True, calm_npcs=True),
    "age-of-peace": Case("age-of-peace", choices=(), dry=True, calm_npcs=True),
    # Approaches to plants sampled during exploration.
    "stoneflower": Case("stoneflower", choices=(), dry=True),
    "saltrice": Case("saltrice"),
    "plantation": Case("plantation"),
    "guard-tower": Case("guard-tower", choices=("confirm", "confirm")),
    "guard-tower-cover": Case("guard-tower", "WaterBreathing", ("confirm", "confirm"),
                              short_breath=True, duration=60),
    "tel-aruhn-entry": Case("tel-aruhn-entry", dry=True),
    # These slopes need a walk beyond the initially loaded tiles.
    "abaelun": Case("abaelun", choices=(), dry=True, tiles=96),
    "frossel": Case("frossel", choices=(), dry=True, tiles=96),
    "frossel-slope": Case("frossel", choices=(), dry=True, tiles=160),
    # Real exits sampled by exterior grid cell. Keep the final point
    # on the slope, swim entry and exit choices up to the planner.
    "rimhull": Case("rimhull", choices=(), dry=True),
    "drurel": Case("drurel", choices=(), dry=True),
    "firewatch": Case("firewatch", choices=(), dry=True, calm_npcs=True),
    "alver-barrel": Case("alver-barrel", choices=(), dry=True),
    "shipping-office": Case("shipping-office", choices=(), dry=True, calm_npcs=True),
    "kadanuran": Case("kadanuran"),
    "pudai": Case("pudai"),
    # A walk across shallows and a deep channel between two shallow mesh
    # points. Landing safely after an unapproved swim must still fail.
    "lliryn-shallows": Case("lliryn-shallows", choices=(), dry=True),
    "lliryn-tomb": Case("lliryn-tomb", choices=(), dry=True, calm_npcs=True),
    "oran-shack": Case("oran-shack"),
    "oran-cancel": Case("oran-shack", choices=("cancel",), result="cancelled"),
    "kreshweed-water": Case("ebon-kreshweed", "restart", ("confirm", "hud"), walk=True, burden=45,
                            start=(48620.1, -141579, -120.806)),
    "kreshweed-water-cancel": Case("ebon-kreshweed", "restart", ("cancel",), "cancelled", walk=True, burden=45,
                                   start=(48620.1, -141579, -120.806)),
    "kreshweed-hud": Case("ebon-kreshweed", "restart", ("confirm", "hud"), walk=True, burden=45,
                          start=(51570.684, -143219.547, 1449.602)),
    "island-hud": Case("vivec-island", choices=("confirm", "hud")),
    # Fresh walks from the hillside after landing, with no remaining Slowfall.
    "kreshweed-landing": Case("ebon-kreshweed", "restart", walk=True, burden=45,
                              start=(51571.1, -143211.2, 1450)),
    "kreshweed-landing-cancel": Case("ebon-kreshweed", "restart", ("cancel",), "cancelled",
                                     walk=True, burden=45, start=(51571.1, -143211.2, 1450)),
    "kreshweed-landing-low": Case("ebon-kreshweed", "wounded", ("cancel",), "cancelled", warning="likely to kill",
                                  walk=True, burden=45, start=(51571.1, -143211.2, 1450)),
    "kreshweed-restart": Case("ebon-kreshweed", "restart", walk=True, burden=45,
                              start=(51334.4, -143211.2, 1287.6)),
    "tower-restart": Case("ebon-pearl", "restart", walk=True, burden=45,
                          start=(51323.109, -143171.219, 1280.167)),
    "kreshweed": Case("ebon-kreshweed", "SlowFall", jumps=1),
    "kreshweed-no-run": Case("ebon-kreshweed", "SlowFall", jumps=1, walk=True),
    "kreshweed-listen": Case("ebon-kreshweed", "spell", ("repeat",) * 6 + ("cancel",),
                             "cancelled", walk=True, burden=45),
    "kreshweed-expire": Case("ebon-kreshweed", "spell", ("advance",) * 10 + ("confirm",), jumps=1,
                             walk=True, burden=45),
    "kreshweed-long": Case("ebon-kreshweed", "long", jumps=1, walk=True, burden=45),
    "kreshweed-spell": Case("ebon-kreshweed", "spell", jumps=1, walk=True, burden=45),
    "tower-spell": Case("ebon-pearl", "spell", jumps=1, walk=True, burden=45),
    "kreshweed-healthy": Case("ebon-kreshweed", "healthy", jumps=1, walk=True, burden=45),
    "tower-healthy": Case("ebon-pearl", "healthy", jumps=1, walk=True, burden=45),
    "kreshweed-loaded": Case("ebon-kreshweed", "SlowFall", jumps=1, walk=True, burden=45),
    "kreshweed-loaded-run": Case("ebon-kreshweed", "SlowFall", jumps=1, burden=45),
    "kreshweed-heavy": Case("ebon-kreshweed", "SlowFall", (), "unreachable", walk=True, burden=75),
    "kreshweed-cancel": Case("ebon-kreshweed", "SlowFall", ("cancel",), "cancelled"),
    "kreshweed-unprotected": Case("ebon-kreshweed", choices=("cancel",), result="cancelled", warning="You may die"),
    "tower": Case("ebon-pearl", "SlowFall", jumps=1),
    # The same start below the Plaza used for the limited exit search
    # in the collision suite. Wait for the banks and ramps to load.
    "vivec-plaza": Case("vivec-swim", wait_tiles=16),
    "vivec-plaza-early": Case("vivec-swim", wait_tiles=5),
    "vivec-plaza-cancel": Case("vivec-swim", choices=("cancel",), result="cancelled", wait_tiles=16),
    # Enter the water from different parts of a rocky shore, then dive
    # beneath a low ceiling. Only the endpoints are supplied to the game.
    "clovis-gold": Case("clovis-gold", calm_npcs=True),
    "remote-crate": Case("remote-crate", calm_npcs=True),
    "overgrown-chest": Case("overgrown-chest", calm_npcs=True),
    "para-ad": Case("para-ad", calm_npcs=True, warning="drown"),
    "para-ad-breathe": Case("para-ad", "WaterBreathing", calm_npcs=True),
    "baris": Case("baris", calm_npcs=True),
    "baris-entrance": Case("baris", start=(0.7836073, -130.80542, -37.847542), calm_npcs=True),
    "lugrub": Case("lugrub", calm_npcs=True),
    "vesi-kollop": Case("vesi-kollop", calm_npcs=True),
    "vesi-kollop-bedroll": Case("vesi-kollop", start=(-57.9049339, -598.822937, 2.3254776), calm_npcs=True),
    "vesi-kollop-cancel": Case("vesi-kollop", choices=("cancel",), result="cancelled", calm_npcs=True),
    "baris-bedroll": Case("baris", start=(-57.9049339, -598.822937, 2.3254776), calm_npcs=True),
    "baris-barrel": Case("baris", start=(86.9233856, -591.920227, -8.11860657), calm_npcs=True),
    "baris-surface": Case("baris", start=(504.758179, -593.758606, -214.47258), calm_npcs=True),
    "baris-cancel": Case("baris", choices=("repeat", "repeat", "cancel"), result="cancelled", calm_npcs=True),
    "baris-air": Case("baris", warning="drown", short_breath=True, calm_npcs=True),
    "baris-breathe": Case("baris", "WaterBreathing", short_breath=True, calm_npcs=True),
    "narsis-kollop": Case("narsis-kollop", calm_npcs=True),
    "narsis-cancel": Case("narsis-kollop", choices=("cancel",), result="cancelled", dry=True, calm_npcs=True),
    "vassamsi": Case("vassamsi", calm_npcs=True),
    "mudan": Case("mudan", calm_npcs=True),
    "vivec-dive": Case("vivec-dive", choices=()),
    "vivec-dive-air": Case("vivec-dive", warning="drown", short_breath=True),
    "vivec-dive-breathe": Case("vivec-dive", "WaterBreathing", choices=(), short_breath=True),
    "pearl-under": Case("pearl-dive", start=(46375, -142350, -220), short_breath=True, warning="drown"),
    "pearl-under-cancel": Case("pearl-dive", start=(46375, -142350, -220), short_breath=True, warning="drown",
                               choices=("cancel",), result="cancelled"),
    "pearl-under-breathe": Case("pearl-dive", "WaterBreathing", start=(46375, -142350, -220), short_breath=True,
                                choices=()),
    "pearl-dive": Case("pearl-dive", choices=()),
    "pearl-dive-air": Case("pearl-dive", warning="drown", short_breath=True),
    "pearl-dive-breathe": Case("pearl-dive", "WaterBreathing", choices=(), short_breath=True),
    "tower-water": Case("ebon-pearl", "restart", start=(48493.23, -141428.047, -120.773)),
    "ministry-drop": Case("ministry-drop", choices=("cancel",), result="cancelled", warning="fall is likely to kill"),
    "ministry-lethal": Case("ministry-drop", jumps=1, result="death", warning="fall is likely to kill"),
    "ministry-protected": Case("ministry-drop", "SlowFall", ("confirm", "confirm"), jumps=1),
    "canal-dive": Case("canal-dive"),
    "puzzle-canal-high": Case("puzzle-canal-high", choices=("confirm",) * 4, calm_npcs=True),
    "puzzle-canal-ledge": Case("puzzle-canal-high", choices=("confirm", "cancel"),
                               result="cancelled", calm_npcs=True),
    "puzzle-canal-bank": Case("puzzle-canal-high", choices=("confirm",) * 3 + ("cancel",),
                              result="cancelled", calm_npcs=True),
    "puzzle-canal-air": Case("puzzle-canal-high", choices=("cancel",), short_breath=True,
                             result="cancelled", warning="drown", calm_npcs=True),
    "puzzle-canal-west": Case("puzzle-canal-west", calm_npcs=True),
    "puzzle-canal-east": Case("puzzle-canal-east", calm_npcs=True),
    "puzzle-canal-cancel": Case("puzzle-canal-west", choices=("cancel",), result="cancelled", calm_npcs=True),
    "puzzle-canal-ramp": Case("puzzle-canal-east", start=(33612, -104950, 480), calm_npcs=True),
    "underworks": Case("underworks", calm_npcs=True),
    "underworks-cancel": Case("underworks", choices=("cancel",), result="cancelled", calm_npcs=True),
    "arena-dive": Case("arena-dive"),
    "tower-no-run": Case("ebon-pearl", "SlowFall", jumps=1, walk=True),
    "tower-loaded": Case("ebon-pearl", "SlowFall", jumps=1, walk=True, burden=45),
    "tower-fly": Case("ebon-pearl", "Levitate"),
    "tower-unprotected": Case("ebon-pearl", choices=("cancel",), result="cancelled", warning="You may die"),
    "tower-cancel": Case("ebon-pearl", "SlowFall", ("cancel",), "cancelled"),
    "tomb-grotto": Case("tomb-grotto", "restart", walk=True, burden=45),
    "tomb-cancel": Case("tomb-grotto", "restart", ("cancel",), "cancelled", walk=True, burden=45),
    "ahemmusa": Case("ahemmusa"),
    "ferila": Case("ferila", choices=("confirm", "confirm")),
    # Approaches through the shallows require footing and no jump or swim.
    "grotto-bank": Case("grotto-bank", choices=(), dry=True),
    "raal": Case("raal-grotto", choices=(), dry=True),
    "nchulegfth": Case("nchulegfth", choices=(), dry=True),
    "ules": Case("ules-grotto", calm_npcs=True),
    "ules-swimmer": Case("ules-grotto", calm_npcs=True, swimmer=(38631, -139040)),
    "gol-swimmer": Case("gol-grotto", calm_npcs=True, swimmer=(32084, -132779)),
    "gol": Case("gol-grotto"),
    "gol-fly": Case("gol-grotto", "Levitate"),
    "gol-walk": Case("gol-grotto", "WaterWalking"),
    "gol-cast": Case("gol-grotto", "cast", ("confirm", "confirm")),
    "gol-expire": Case("gol-grotto", "expire", duration=15),
    "gol-wade": Case("gol-grotto", "wade", ("confirm", "confirm")),
    "gol-cancel": Case("gol-grotto", choices=("cancel",), result="cancelled"),
    # Water Walking needs more clearance. The wider deck can also
    # force a dive at the near edge or close the target off completely.
    "pier-swim": Case("vivec-island", pier=86),
    "pier-walk": Case("vivec-island", "WaterWalking", pier=86),
    "pier-cast": Case("vivec-island", "cast", ("confirm", "confirm"), pier=86),
    "pier-low": Case("vivec-island", pier=40),
    "pier-dive": Case("pier-dive", pier=86),
    "pier-under": Case("pier-dive", pier=40),
    "pier-cancel": Case("pier-dive", choices=("cancel",), result="cancelled", pier=40),
    "pier-blocked": Case("pier-dive", choices=(), result="unreachable", pier=-166),
    "island": Case("vivec-island"),
    "island-tired": Case("vivec-island", fatigue=30),
    "island-walk": Case("vivec-island", "WaterWalking"),
    # Give the fixture time to place an obstruction during the warning.
    "island-block": Case("vivec-island", "WaterWalking", ("advance",) * 3 + ("confirm",), "stopped", obstruct=True),
    "island-cast": Case("vivec-island", "cast", ("confirm", "confirm")),
    "island-expire": Case("vivec-island", "expire", duration=14),
    "island-wade": Case("vivec-island", "shore"),
    "change": Case("dive", "change", ("advance", "confirm", "cancel"), "cancelled"),
    "move": Case("dive", "SlowFall", ("move",), "cancelled"),
    "repeat": Case("dive", "SlowFall", ("repeat", "cancel"), "cancelled"),
    "reselect": Case("dive", "SlowFall", ("reselect",), "cancelled"),
    "dive-walk": Case("dive", choices=(), effect="WaterWalking", result="unreachable"),
    "dive-fly": Case("dive", "Levitate"),
    "dive-air": Case("dive", warning="drown", short_breath=True),
    "terrace-air": Case("terrace-dive", choices=("confirm", "cancel"), result="cancelled",
                        warning="drown", short_breath=True),
    "dive-air-spell": Case("dive", "WaterBreathing", short_breath=True),
    "terrace-air-delay": Case("terrace-dive", "WaterBreathing", ("delay", "cancel"), result="cancelled",
                              short_breath=True, duration=19),
    "terrace-air-spell": Case("terrace-dive", "WaterBreathing", ("confirm", "confirm"), short_breath=True),
    "wait": Case("dive", "SlowFall", (), "confirmation-required"),
    "drop": Case("drop"),
    "dive-delay-air": Case("dive", "WaterBreathing", ("delay", "cancel"), result="cancelled", short_breath=True,
                           duration=20, walk=True),
    "dive-delay-fly": Case("dive", "Levitate", ("delay", "cancel"), result="cancelled", duration=16),
    "drop-delay-accept": Case("drop", "long", ("delay", "confirm"), duration=15),
    "drop-delay": Case("drop", "long", ("delay", "cancel"), result="cancelled", duration=15),
    "kreshweed-delay-accept": Case("ebon-kreshweed", "long", ("delay", "confirm"), jumps=1,
                                   duration=54, walk=True, burden=45),
    "kreshweed-delay": Case("ebon-kreshweed", "long", ("delay", "cancel"), result="cancelled",
                            duration=54, walk=True, burden=45),
    "kreshweed-lethal": Case("ebon-kreshweed", "long", ("delay", "cancel"), result="cancelled", health=8,
                             duration=54, walk=True, burden=45),
    "side": Case("side"),
    "far-side": Case("far-side", tiles=8),
    "side-cancel": Case("side", choices=("cancel",), result="cancelled"),
    "side-collapse": Case("side-collapse", result="safe-stop"),
    "side-isolated": Case("side-isolated", choices=("cancel",), result="cancelled", warning="This crossing only"),
    "side-dispel": Case("side-isolated", "dispel", ("confirm", "confirm"), result="stopped",
                        warning="This crossing only"),
    "side-expire": Case("side-isolated", "expire", duration=4, result="stopped", warning="This crossing only"),
    "side-plunge": Case("side-isolated", choices=("confirm",), result="stopped", warning="This crossing only"),
    "collapse": Case("collapse", result="safe-stop"),
    "high": Case("high"),
    "high-water": Case("high-water"),
    "high-shelf": Case("high-shelf", choices=(), result="unreachable"),
    "high-slow": Case("high", "SlowFall"),
    "high-hit": Case("high", "hit", result="safe-stop"),
    "dive": Case("dive"),
    "dive-slow": Case("dive", "SlowFall"),
    "dive-breathe": Case("dive", "WaterBreathing"),
    "gap": Case("gap", jumps=1),
    "gap-direct": Case("gap", choices=("direct", "confirm"), jumps=1, result="stopped",
                       warning="This crossing only"),
    "gap-lava": Case("gap-lava", jumps=1, result="death", health=4, warning="one second on the ground"),
    "gap-lava-stop": Case("gap-lava", choices=("direct", "confirm"), jumps=1, result="stopped",
                          warning="land on Lava"),
    "gap-lava-cancel": Case("gap-lava", choices=("direct", "cancel"), result="cancelled",
                            warning="land on Lava"),
    "late-gap-lava": Case("late-gap-lava", choices=("confirm", "confirm"), jumps=1, health=4, result="death"),
    "late-gap-lava-cancel": Case("late-gap-lava", choices=("confirm", "cancel"), health=4, result="cancelled"),
    "late-landing": Case("late-landing", choices=("confirm", "confirm"), health=4, result="death"),
    "late-landing-cancel": Case("late-landing", choices=("confirm", "cancel"), health=4, result="cancelled"),
    "gap-around": Case("late-gap", choices=("advance", "confirm", "walk-around"), dry=True),
    "gap-opens": Case("late-gap", choices=("advance", "confirm", "confirm"), jumps=1),
    "gap-opens-cancel": Case("late-gap", choices=("advance", "confirm", "cancel"), result="cancelled"),
    "terraces": Case("terraces", choices=("confirm", "confirm")),
    "terraces-stop": Case("terraces", choices=("confirm", "cancel"), result="cancelled"),
    "terrace-dive": Case("terrace-dive", choices=("confirm", "confirm")),
    "rail-dive": Case("rail-dive", choices=("confirm", "confirm"), jumps=1),
    "rail-blocked": Case("rail-blocked", choices=(), result="unreachable"),
    "rail-direct-blocked": Case("rail-blocked", choices=("direct",), result="unreachable"),
    "terrace-dive-stop": Case("terrace-dive", choices=("confirm", "cancel"), result="cancelled"),
    "gap-drop": Case("gap-drop", choices=("confirm", "confirm"), jumps=1),
    "gap-stop": Case("gap-drop", choices=("confirm", "cancel"), result="cancelled", jumps=1),
    "broken": Case("broken", choices=(), result="unreachable"),
    "detour": Case("detour", choices=()),
    "late-lava": Case("late-lava", walk=True),
    "late-lava-cancel": Case("late-lava", choices=("cancel",), result="cancelled", walk=True),
    "detour-around": Case("late-detour", choices=("advance", "confirm", "walk-around"), dry=True),
    "detour-opens": Case("late-detour", choices=("advance", "confirm", "confirm")),
    "detour-opens-cancel": Case("late-detour", choices=("advance", "confirm", "cancel"), result="cancelled"),
    "actor": Case("actor", choices=(), dry=True),
    "hlerynhul": Case("hlerynhul", jumps=1),
    "hlormaren": Case("hlormaren", choices=("confirm", "confirm"), jumps=1),
    # Running can slide past the actor without triggering the recovery under test.
    "actor-side": Case("actor-side", choices=(), dry=True, walk=True),
    "edge-lava": Case("edge-lava", choices=()),
    "floor-trap": Case("floor-trap", choices=()),
    "acid-start": Case("acid-start", choices=("direct", "repeat", "cancel"), result="cancelled"),
    "acid-start-go": Case("acid-start", choices=("direct", "confirm"), result="stopped"),
    "wider-field": Case("wider-field", choices=("confirm", "confirm"), health=37),
    "wider-field-cancel": Case("wider-field", choices=("confirm", "cancel"), result="cancelled", health=37),
    "steady-field": Case("steady-field", health=37),
    "moving-field": Case("moving-field", choices=("confirm", "confirm")),
    "moving-field-cancel": Case("moving-field", choices=("confirm", "cancel"), result="cancelled"),
    "changed-field": Case("changed-field", choices=("confirm", "confirm")),
    "changed-field-cancel": Case("changed-field", choices=("confirm", "cancel"), result="cancelled"),
    "adjoining": Case("adjoining", warning="You may die"),
    "adjoining-cancel": Case("adjoining", choices=("cancel",), result="cancelled", warning="You may die"),
    "acid": Case("acid", warning="You may die"),
    "acid-cancel": Case("acid", choices=("cancel",), result="cancelled", warning="You may die"),
    "lava": Case("lava", choices=("confirm", "confirm")),
    "lava-contact": Case("lava-contact", choices=("confirm", "cancel"), result="cancelled"),
    "lava-drop": Case("lava-drop", choices=("confirm", "confirm")),
    "drop-lava": Case("drop-lava", choices=("confirm", "confirm")),
    "drop-lava-stop": Case("drop-lava", choices=("confirm", "cancel"), result="cancelled"),
    "lava-stop": Case("lava", choices=("confirm", "cancel"), result="cancelled"),
}

# Force partial mesh queries independently of streaming speed. Keep
# every other condition identical to the corresponding unrestricted walk.
for target in ("kreshweed", "tower"):
    for suffix in ("", "-spell", "-restart"):
        CASES[target + "-sparse" + suffix] = replace(CASES[target + suffix], query_nodes=16)


# Keep the distant shore outside the map at the start. Physics and
# the approach to the upper edge are still available.
for target in ("kreshweed-spell", "tower-spell", "tomb-grotto", "gol-expire", "gol-walk"):
    CASES[target + "-tiles"] = replace(CASES[target], tiles=96)


def responses(case):
    # Ask for the full announcement once per decision. Keep the no-input
    # test silent and let explicit Home tests control their own repetition.
    actions = []
    for choice in case.choices:
        if choice == "direct":
            actions.append(choice)
            continue
        if (choice not in ("repeat", "interrupt", "hud", "map-hud", "map-cancel")
                and (not actions or actions[-1] in ("confirm", "delay", "long-delay", "direct"))):
            actions.append("repeat")
        actions.append(choice)
    return actions


def decision_seconds(actions):
    # AutoWalkTest spends one second on each prompt response. Delayed
    # confirmations also hold the character still with the spell clock running.
    delay = {"delay": 10, "long-delay": 25}
    prompts = {"confirm", "cancel", "repeat", "advance", "reselect", "move", "walk-around", *delay}
    return sum(1 + delay.get(action, 0) for action in actions if action in prompts)


def prepare(job, name, case, variant, replay=False):
    if replay:
        # Preserve the save's character, movement settings and enemies.
        data = job / (name + "-data")
        (data / "scripts").mkdir(parents=True)
    else:
        data = fixture(job, name, 0, monitor=True, clear_fish=True, walk=case.walk, fatigue=case.fatigue,
                       speed=case.speed)
    scripts = data / "scripts" / "crossings"
    scripts.mkdir()
    manifest = data / "collision.omwscripts"

    def add(kind, filename, params):
        source = (BASE / filename).read_text(encoding="utf-8")
        (scripts / filename).write_text(params + source, encoding="utf-8")
        with manifest.open("a", encoding="utf-8") as f:
            f.write(f"{kind}: scripts/crossings/{filename}\n")

    if case.dry or case.calm_npcs or case.route in (
            "ahemmusa", "ferila", "saltrice", "plantation", "guard-tower", "kadanuran", "pudai", "oran-shack"):
        (scripts / "calm.lua").write_bytes((BASE.parent / "calm.lua").read_bytes())
        with manifest.open("a", encoding="utf-8") as file:
            targets = "CREATURE, NPC" if case.calm_npcs else "CREATURE"
            file.write(f"{targets}: scripts/crossings/calm.lua\n")

    if case.effect or case.health or case.burden:
        effect = "WaterWalking" if case.effect in ("cast", "expire", "wade", "shore", "dispel") else case.effect
        if case.effect == "change":
            effect = "WaterBreathing"
        # Aim for the middle of the water on each route. Starting sooner
        # while a spell is active must still exercise the change to swimming.
        duration = case.duration or "nil"
        during = str(case.effect == "cast").lower()
        change = str(case.effect == "change").lower()
        wade = str(case.effect in ("wade", "shore")).lower()
        next_cell = str(case.route == "gol-grotto").lower()
        add("PLAYER", "effects.lua",
            f"local effect, duration, burden = '{effect}', {duration}, {case.burden}\n"
            f"local healthOverride = {case.health or 'nil'}\n"
            f"local dispel = {str(case.effect == 'dispel').lower()}\n"
            f"local healthy = {str(case.result != 'safe-stop' and 'delay' in case.choices).lower()}\n"
            f"local during, change, nextCell, wade = {during}, {change}, {next_cell}, {wade}\n")

    if case.obstruct:
        mode = "seal" if case.route == "nasinammu" else "obstruct"
        add("GLOBAL", "platform.lua", f"local mode = '{mode}'\n")

    if case.swimmer:
        x, y = case.swimmer
        add("GLOBAL", "platform.lua",
            f"local mode, x, y, intercept = 'swimmer', {x}, {y}, {str(case.intercept).lower()}\n")

    if case.bystander:
        x, y, z = case.bystander
        add("GLOBAL", "platform.lua", f"local mode, x, y, z = 'bystander', {x}, {y}, {z}\n")

    if case.pier:
        cover = "roof" if case.route == "pier-dive" else "pier"
        add("GLOBAL", "platform.lua", f"local mode, height = '{cover}', {case.pier}\n")

    source = BASE / f"{case.route}.json"
    if case.route in ("vivec-dive", "vivec-swim"):
        source = BASE.parent / "collision" / "routes" / source.name
    if source.is_file():
        route = read_route(source)
        route.pop("expect", None)  # Each crossing variant supplies its own expected outcome.
    else:
        add("GLOBAL", "platform.lua", f"local mode = '{case.route}'\n")
        drop = case.route in ("drop", "collapse", "side", "far-side", "side-collapse", "side-isolated",
                              "terraces", "tall-terraces", "slip", "attack", "gap-drop", "lava-drop", "drop-lava",
                              "lava-landing", "late-landing")
        dock = case.route in ("terrace-dive", "rail-dive", "rail-blocked")
        plunge = case.route in ("high-water", "high-shelf")
        start_z = {"dive": 750, "high": 1470, "isolated": 1470, "terraces": 960, "tall-terraces": 1720}.get(
            case.route, 3520 if plunge else 960 if dock else 670 if drop else 440)
        end_z = -196 if dock or plunge else 380 if drop or case.route in ("high", "isolated") else 440
        end = [36100, -75532, -196] if case.route == "dive" else [36100, -75160, end_z]
        start_y = -77082 if case.route == "far-side" else -76214
        x = 36162 if case.route == "actor-side" else 36100
        end[0] = x
        route = dict(cell="Vivec, Foreign Quarter", start=[x, start_y, start_z],
                     kind="point", target=end, timeout=40)
    if case.start:
        route["start"] = list(case.start)
    if case.target:
        route["target"] = list(case.target)
    route["crossings"] = responses(case)
    if replay:
        config, settings = "", ""
        if manifest.exists():
            config = f'data="{data.as_posix()}"\ncontent={manifest.name}\n'
    else:
        config, settings = options(data, variant, None)
    # Each profile runs exactly once. Keep the generated tiles in memory.
    settings += "[Navigator]\nwrite to navmeshdb = false\n"
    if case.query_nodes:
        settings += f"max nav mesh query nodes = {case.query_nodes}\n"
    if case.tiles:
        settings += f"max tiles number = {case.tiles}\n"
    if case.tiles or case.wait_tiles:
        settings += f"wait until min distance to player = {case.wait_tiles or 2}\n"
    acid = case.route in ("acid", "adjoining", "changed-field", "acid-start")
    if case.short_breath or case.route == "floor-trap" or acid:
        # Include only the records needed by this profile.
        def field(tag, data):
            return struct.pack("<4sI", tag, len(data)) + data

        def record(tag, data):
            return struct.pack("<4sIII", tag, len(data), 0, 0) + data

        count = 2 if acid else 1
        header = field(b"HEDR", struct.pack("<fI32s256sI", 1.3, 0, b"Autowalk test", b"", count))
        if case.short_breath:
            value = field(b"NAME", b"fHoldBreathTime\0") + field(b"FLTV", struct.pack("<f", 3.0))
            extra = record(b"GMST", value)
            filename = "breath.omwaddon"
        elif acid:
            # The contact is known, but its per-second cost is a script variable.
            rate = b"1" if case.route == "acid-start" else b"20"
            script = (b"begin test_acid_damage\nfloat loss\nset loss to " + rate
                      + b"\nHurtStandingActor, loss\nend test_acid_damage\n")
            value = (field(b"SCHD", struct.pack("<32s5I", b"test_acid_damage", 0, 0, 1, 0, 5))
                     + field(b"SCVR", b"loss\0") + field(b"SCDT", b"") + field(b"SCTX", script))
            extra = record(b"SCPT", value)
            value = (field(b"NAME", b"test_acid\0") + field(b"MODL", b"i\\In_lava_256.NIF\0")
                     + field(b"FNAM", b"Acid\0") + field(b"SCRI", b"test_acid_damage\0"))
            extra += record(b"ACTI", value)
            filename = "acid.omwaddon"
        else:
            # Exercise the door collision group with a scripted floor
            # trap. Use the same installed mesh and script as edge-lava.
            value = (field(b"NAME", b"test_floor_trap\0") + field(b"MODL", b"i\\In_lava_256.NIF\0")
                     + field(b"SCRI", b"lava\0"))
            extra = record(b"DOOR", value)
            filename = "trap.omwaddon"
        (data / filename).write_bytes(record(b"TES3", header) + extra)
        config += f"content={filename}\n"
    # The collision suite already sets the seed for its swim controls.
    if "random-seed=" not in config:
        config += "random-seed=19\n"
    return route, config, settings


def check_holds(rows, expected, attack=False):
    holds = 0
    start = previous = None
    for row in rows:
        position = tuple(float(row[key]) for key in ("x", "y", "z"))
        if row["prompt"] != "1":
            previous = position
            start = None
            continue
        if any(float(row[key]) != 0 for key in ("jump", "forward", "side", "turn")):
            return "movement input while waiting for confirmation"
        if start is None:
            # A new threat can stop the game mid-stride or mid-stroke.
            # A last queued move can land before the first paused sample.
            # The entire decision itself must still be stationary.
            if holds and not attack and row["swimming"] != "1" and math.dist(previous, position) > 0.02:
                return "offered another crossing before the player came to rest"
            start = position
            holds += 1
        if math.dist(start, position) > (0.02 if holds > 1 else 2):
            return "position changed during a prompt"
    if holds != expected:
        return f"expected {expected} distinct pauses, found {holds}"
    return ""


def dive_measurements(log, rows):
    """Keep the original forecast separate from any revised choice at the waterline."""
    def values(line):
        return {key: ("permanent" if value == "inf" else float(value))
                for key, value in re.findall(r"(\w+)=(inf|[0-9.]+(?:e[+-]?\d+)?)\b", line)}

    estimates = [values(line) for line in log.splitlines() if "autowalk dive estimate " in line]
    ascent = re.search(r"autowalk test manual return (.+)", log)
    if not estimates and not ascent:
        return {}
    summary = dict(estimates=estimates, confirmations=log.count("autowalk crossing confirmed "))
    if ascent:
        summary["manual_return"] = values(ascent[1])
        failure = re.search(r"reason=([\w-]+)", ascent[1])
        if failure:
            summary["manual_return"]["failure"] = failure[1]
    confirmed = re.search(r"autowalk crossing confirmed .* walkSeconds=(\S+)", log)
    diving = re.search(r"autowalk diving (.+)", log)
    if confirmed and diving:
        start = values(diving[1])
        summary["at_dive"] = start
        summary["approach_seconds"] = round(start["walkSeconds"] - float(confirmed[1]), 3)
        finish = re.search(r"autowalk crossing completed .* walkSeconds=(\S+)", log[diving.end():])
        if finish:
            summary["dive_seconds"] = round(float(finish[1]) - start["walkSeconds"], 3)
        if rows and rows[-1]["submerged"] == "1":
            # The actor need not be fully submerged at the first downward input.
            last_air = next((r for r in reversed(rows) if r["submerged"] == "0"), rows[0])
            summary["submerged_seconds"] = round(float(rows[-1]["seconds"]) - float(last_air["seconds"]), 3)
            summary["breath_left"] = float(rows[-1]["breath"])
    return summary


def check(case, directory, result, trace):
    status, _, code = result
    if code != 0 or not trace or not (directory / "openmw.log").is_file():
        return f"expected {case.result} and a clean exit, got {result}"
    log = (directory / "openmw.log").read_text(encoding="utf-8", errors="replace")
    with (directory / "trace.csv").open(encoding="utf-8") as file:
        rows = list(csv.DictReader(file))
    # Preserve the arrival measurements even when the separate trip
    # back to air fails. Both still have to pass the requested check.
    if "autowalk dive estimate " in log or "autowalk test manual return " in log:
        trace["dive"] = dive_measurements(log, rows)
    if status != case.result:
        return f"expected {case.result} and a clean exit, got {result}"
    # Check what a normal player can send, independently of the test-only CSV.
    if case.route == "high" and not case.effect and not case.health:
        damage = re.search(r"walk trace event=damage .*? loss=([\d.]+) fall=([\d.]+)", log)
        if not damage or min(map(float, damage.groups())) < 10 or "walk trace event=arrived" not in log:
            return "missing the fall and outcome in the normal game log"
    if case.route == "high-shelf" and "walk trace event=refused" not in log:
        return "missing the refusal in the normal game log"
    if case.route == "gap-drop" and case.result == "cancelled" and "walk trace event=stopped" not in log:
        return "missing the cancelled walk in the normal game log"
    if case.route == "gap-drop" and case.result == "cancelled":
        if not re.search(r"walk sample .*? jump=1", log) or not re.search(r"walk sample .*? forward=1", log):
            return "the movement history missed the jump or forward input before cancellation"
    counts = [int(n) for n in re.findall(r"walk trace event=.*? samples=(\d+)", log)]
    if max(counts, default=0) > 64 or sum(counts) != log.count("[a11y] walk sample t="):
        return "incomplete or oversized movement history in the normal game log"
    if case.swimmer:
        if "Crossing swimmer" not in log or not re.search(r"autowalk surface obstruction .*actor=1 detour=[1-9]", log):
            return "the swimmer did not block a turn and cause a checked correction"
        if case.intercept:
            if "Crossing interception" not in log or log.count("changeSide=1") != 1:
                return "expected one change of side after the first sideways stroke was blocked"
            change = log.index("changeSide=1")
            if not log.index("Crossing interception") < change < log.find("autowalk diving elapsed="):
                return "the checked change of side must precede the original dive"
        if case.route in ("para-ad", "broken-broadsword"):
            obstruction = log.find("autowalk surface obstruction")
            if not 0 < obstruction < log.find("autowalk diving elapsed=") or not trace["submerged"]:
                return "the swimmer detour must rejoin the surface leg before the dive"
        elif any(row["submerged"] == "1" for row in rows) or "autowalk crossing completed at" not in log:
            return "swim correction failed to stay on the surface and reach the bank"
    if case.bystander:
        # A wandering actor can move out of the way without testing
        # the long approach. Require the nearby obstruction, a detour
        # well before the first drop, and the original crossing.
        occupied = re.findall(
            r"autowalk crossing approach occupied at (\S+) detour=[1-9]\d* turns=(\d+) nextDistance=(\S+) radius=(\S+)",
            log.split("autowalk crossing entered", 1)[0])
        if "Crossing bystander" not in log or not any(
                int(turns) > 2 and float(distance) > 12 * float(radius)
                and math.dist(tuple(map(float, at.split(","))), case.bystander) < 30
                for at, turns, distance, radius in occupied):
            return "did not bypass the actor on the long dry approach"
        if "autowalk crossing detour on dry approach" not in log or "moving past actor" in log:
            return "did not walk around the actor with collision enabled"
        if log.count("autowalk crossing completed") != len(case.choices):
            return "did not finish the approved descents after the detour"
    if case.calm_npcs and "Collision combat hit" in log:
        return "a combat hit interrupted the reduced aggression check"
    if case.route == "slip":
        if ("Crossing slip" not in log or "autowalk unexpected water entry committed=0" not in log
                or "autowalk surfacing" not in log or "crossing entered" in log or not trace["submerged"]):
            return "did not discard approval and surface after accidental immersion on the approach"
    elif unconfirmed_swim(rows, log):
        return "swam before the approved entry or outside a confirmed water crossing"
    briefs = [line.split("crossing offered ")[1] for line in log.splitlines() if "autowalk crossing offered " in line]
    prompts = [line.split("crossing details ")[1] for line in log.splitlines() if "autowalk crossing details " in line]
    for action, reason in (("move", "CrossingPositionChanged"), ("reselect", "CrossingTargetChanged"),
                           ("advance", "CrossingEffectChanged")):
        if action in case.choices and (action != "advance" or case.effect == "change"):
            if f"autowalk crossing changed reason={reason}" not in log:
                return f"missing the reason for rejecting {action}"
    if case.effect == "spell":
        # Cast at 2.6 seconds and ask to walk at 5. Only the initial
        # player tile check can use spell time. A longer detour tile
        # wait must hold the game until the first decision.
        first = re.search(r"autowalk decision .*?slowfallSeconds=([\d.]+)", log)
        if not first or float(first[1]) < 5:
            return "spent too much of the ten-second spell waiting for the map"
        if "confirm" in case.choices and "advance" not in case.choices:
            # Confirmation reads the live effect again. Repeating the
            # original text alone could hide an expired spell.
            approved = re.search(r"autowalk decision result=offer .*?slowfallSeconds=([\d.]+).*? recheck=1", log)
            if not approved or abs(float(first[1]) - float(approved[1])) > 0.1:
                return "Slowfall time changed between the route check and confirmation"
        before = log[:first.start()]
        if "waiting for detour tiles" in before:
            if ("autowalk map pause=1 retries=0" not in before or "autowalk map pause=0" in before
                    or "autowalk map pause=0" not in log[first.end():] or not rows or rows[0].get("loading") != "1"):
                return "waited for detour tiles without pausing the spell"
    expired = case.effect == "spell" and "advance" in case.choices
    # A changed plan can stop with a replacement proposal or leave
    # no route at all. Neither outcome may accept the stale approval.
    stale = (case.result == "stopped" and case.route not in ("isolated", "side-isolated")
             and "direct" not in case.choices)
    stale = stale or case.obstruct or case.effect == "change"
    choices = case.choices.count("confirm") if not stale else 0
    choices += case.choices.count("delay") + case.choices.count("long-delay")
    # The first key reveals a newly available route without starting movement.
    choices -= int(case.route in ("late-detour", "late-gap"))
    if expired and (not re.search(r"autowalk decision result=offer .*?slowfall=0 .*? recheck=1", log)
                    or "autowalk crossing changed" in log):
        return "expected the disclosed expiry with no change to the launch or damage"
    if any(c.startswith("map-") for c in case.choices):
        if "autowalk map pause=1" not in log or "autowalk map pause=0" not in log:
            return "did not enter and release the map pause"
        if "map-hud" in case.choices and "autowalk test closed HUD during map pause" not in log:
            return "did not close the HUD while waiting for the map"
    if case.route in ("shaamishalk", "hlaalu-underworks"):
        for warnings in (briefs, prompts):
            if len(warnings) != 1 or not re.search(r"Walk about [1-9][0-9]{2} metres first\.", warnings[0]):
                return "missing the length of the walk to the crossing"
        if trace["max_displacement"] > 1 or "autowalk crossing entered" in log:
            return "started walking after cancelling the long approach"
    if case.route == "bapatipi" and case.result == "pass" and "autowalk long detour" not in log:
        return "missing the length of the detour"
    decisions = sum(c not in ("repeat", "advance", "interrupt", "direct", "hud", "map-cancel", "map-hud")
                    for c in case.choices)
    if len(briefs) != decisions + (case.result == "confirmation-required"):
        return f"unexpected number of offers ({len(briefs)})"
    if len(prompts) != responses(case).count("repeat"):
        return "expected full details on each Home press"
    for brief in briefs:
        if ("Paused." not in brief or "Home for details" not in brief
                or any(word in brief for word in ("different edge", "seconds left", "hillside", "far bank"))):
            return "expected a short initial warning"
    if case.effect == "spell" and not all(s in briefs[0] for s in ("deep water", "Slowfall may expire", "health")):
        return "summary omitted a descent risk"
    if case.choices.count("repeat") > 1 and len(set(prompts)) != 1:
        return "the plan or spell countdown changed while paused"
    for prompt in briefs + prompts:
        if not all(key in prompt for key in ("Shift and Enter", "Home", "Escape")):
            return "missing confirmation, details or cancellation instructions"
        at_water_stop = (case.route == "side-isolated" and "risk has changed" in prompt
                         and "stops in the water" in prompt)
        if "#{Interface:" in prompt or ("metre" not in prompt and not at_water_stop) or "look for" in prompt:
            return "unresolved speech, missing distance or speculative advice"
    if case.burden and f"Crossing burden\t{case.burden}" not in log:
        return "missing test load"
    if case.warning and (not briefs or case.warning not in briefs[0]):
        return f"missing consequence in first warning: {case.warning}"
    if case.result == "death":
        risk = {"para-ad": "fatal-dive", "lava-contact": "fatal-terrain",
                "choice-lava": "fatal-terrain", "lava-landing": "fatal-contact",
                "gap-lava": "fatal-contact", "late-landing": "fatal-contact",
                "late-gap-lava": "fatal-contact"}.get(case.route, "fatal-fall")
        if case.effect == "collapse":
            risk = "exhaustion"
        approvals = re.findall(r"autowalk crossing confirmed .*? risk=(\S+)", log)
        if not approvals or approvals[-1] != risk:
            return f"missing confirmation of {risk}"
        if "interrupt" in case.choices:
            if "autowalk crossing ended reason=cancelled confirmed=1 committed=1" not in log:
                return "manual movement did not release the active crossing"
        elif "autowalk crossing ended reason=death confirmed=1 committed=1" not in log:
            return "the crossing ended before death"
        elif case.health:
            # At less than one health the engine records zero. Count the
            # actual change, including the last fraction, not overkill.
            losses = re.findall(r"autowalk crossing (?:completed|ended reason=death) .*?acceptedLoss=(\S+)", log)
            if abs(sum(map(float, losses)) - case.health) > 0.05:
                return "the accepted damage log disagrees with health lost through death"
    if case.health and abs(trace["starting_health"] - case.health) > 0.1:
        return "starting health override failed"
    if case.walk:
        if "Collision alwaysRun\tfalse\trun\tfalse" not in log:
            return "expected Always Run to be off"
        if any(row["run"] == "1" or row["running"] == "1" for row in rows):
            return "forced running during a walking crossing"
    if case.dry and (trace["min_swim_fatigue"] is not None or not trace["ended_on_ground"]):
        return "expected a walk on dry ground"
    if case.route == "oran-shack" and (not prompts or "Swim about" not in prompts[0]):
        return "missing the swim between two areas of shallow water"
    if case.route in (
            "kadanuran", "pudai", "oran-shack", "rissun", "arano", "suran-beach") and case.result == "pass":
        if (trace["started_swimming"] or trace["min_swim_fatigue"] is None or not trace["ended_on_ground"]
                or trace["ended_swimming"] or trace["min_health"] < trace["starting_health"]):
            return "expected a swim between banks and an arrival on foot without health loss"
        if log.count("autowalk wading exit detour clear=1") > 1:
            return "repeated a correction at the same exit"
    if case.route in ("kothol-foot", "farusea"):
        if "autowalk within reach while blocked " not in log:
            return "did not check reach while the approach was blocked"
        if "autowalk recovery stall" in log or "moving past actor" in log:
            return "tried to get past the obstacle while the door was in reach"
    if case.dry and log.count("autowalk rechecking approach from actual footing") > 1:
        return "repeated a final approach after reaching a different height"
    if case.route in ("actor", "actor-side"):
        if "Crossing actor" not in log or " around actor" not in log or "moving past actor" in log:
            return "expected a dry detour around a body with collision still on"
        passing = [float(row["x"]) for row in rows if abs(float(row["y"]) + 75780) < 40]
        x = 36162 if case.route == "actor-side" else 36100
        if not passing or min(abs(px - x) for px in passing) < 48:
            return "did not walk clear of the actor"
        if case.route == "actor-side" and max(passing) > x:
            return "expected to pass on the wider side of the deck"
    if case.tiles and case.route in ("ebon-kreshweed", "far-side") and "probedWalkEnd=1" not in log:
        return "expected a ledge search from physically checked ground"
    if case.dry and case.query_nodes:
        if not re.search(r"autowalk mesh from goal .*connected=1", log):
            return "expected a complete forward walk using checkpoints from the destination"
    elif case.query_nodes and not re.search(r"autowalk decision result=offer .*graph=1", log):
        return "expected a connected graph route beyond the partial mesh"
    if case.route == "high-shelf":
        refused = re.findall(r"autowalk decision result=refused (.*)", log)
        if not refused or not re.search(r"\bblockedDrops=[1-9]\d*\b", refused[-1]):
            return "missing the obstruction above water in the refusal"
        key = "AutoWalkBlockedLanding" + ("SearchLimit" if "limited=1" in refused[-1] else "")
        if f"reason={key} " not in refused[-1]:
            return "expected the blocked drop and any limit on the search for another entry"
    if case.route == "rail-blocked" and "direct" in case.choices:
        if "AutoWalkNoCrossing" not in log or "autowalk crossing entered" in log or trace["max_displacement"] > 1:
            return "a direct request through a wall needs a physical refusal without moving"
    if case.route == "gap" and "Jump a gap" not in prompts[0]:
        return "missing gap warning"
    if case.route in ("terraces", "gap-drop"):
        first = "Jump a gap" if case.route == "gap-drop" else "Drop about"
        if first not in prompts[0] or "Drop about" not in prompts[1]:
            return "missing separate decisions for the two hazards"
        if case.result == "cancelled" and abs(trace["end_position"][2] - 670) > 5:
            return "cancelling the second crossing did not leave the player on the middle terrace"
        if "graph=1" not in log or trace["ended_swimming"] or not trace["ended_on_ground"]:
            return "expected a connected search and a stop on the platform"
    if case.short_breath:
        # A submerged actor spends the three seconds of air during setup.
        empty = trace["started_submerged"] and not case.effect
        if abs(float(rows[0]["breath"]) - (0.0 if empty else 3.0)) > 0.01:
            return "short breath fixture did not take effect"

    if case.pier:
        if f"Crossing pier\t{case.pier}" not in log:
            return "the pier was not placed"
        if case.route == "pier-dive":
            if case.result == "unreachable":
                if trace["submerged"] or not re.search(
                        r"result=refused reason=AutoWalkDiveSearchLimit .*diveLimited=1", log):
                    return "expected to stop at the surface after checking beneath the deck"
            elif case.pier == 40:
                if ("underwater" not in briefs[0] or "route with turns" not in prompts[0]
                        or not re.search(r"diveTurns=[1-9]", log)):
                    return "expected a dive around the edge of the deck"
                if case.result == "pass" and not any(
                        row["submerged"] == "1" and float(row["y"]) < -75904 for row in rows):
                    return "did not dive at the near edge"
            if case.result == "pass" and rows[-1]["submerged"] != "1":
                return "expected to reach the point under the deck"
            if case.result == "cancelled" and trace["submerged"]:
                return "dived after cancelling"
        if case.route == "vivec-island":
            crossing = [row for row in rows if abs(float(row["x"]) - 36400) <= 64]
            if not crossing:
                return "missing the pier crossing"
            distance = min(abs(float(row["y"]) + 73567) for row in crossing)
            if case.effect == "cast" and "autowalk water walking detour to the same bank" not in log:
                return "missing a fresh offer around the pier after gaining Water Walking"
            if case.effect or case.pier == 40:
                if distance < 235:
                    return "expected a detour around the pier"
            elif distance > 180 or not all(row["swimming"] == "1" for row in crossing):
                return "expected to swim under the pier"
    if case.route == "madas":
        if ("underwater" not in briefs[0] or "bankStep=0" not in log or trace["started_swimming"]
                or not trace["submerged"] or not trace["ended_swimming"]):
            return "expected a walk down the beach and a dive to the submerged door"
    if case.route == "bosara-barracks":
        if len(briefs) != len(case.choices) or len(prompts) != len(briefs):
            return "expected a separate offer for each required descent"
        if not case.start and ("First of 3 planned descents" not in briefs[0]
                               or "2 more descents" not in prompts[0] or "Later falls" not in briefs[0]):
            return "missing the number and cumulative risk of the lower drops"
        if "First of two descents" not in briefs[-1] or "second fall could cost" not in prompts[-1]:
            return "missing the way down from below the destination"
        if case.result == "cancelled" and abs(trace["end_position"][2] - 1764) > 40:
            return "left the first landing after cancelling"
    if case.route in ("vas-wreck", "chunzefk-mid", "nasinammu"):
        if (not all("Drop about" in p for p in prompts)
                or log.count("autowalk descent lip=") != choices):
            return "missing a separate dry descent and its checked takeoff"
        if case.route in ("chunzefk-mid", "nasinammu") and not case.start:
            expected = 1 if case.obstruct else 2
            if (len(prompts) != expected or "First of two descents" not in briefs[0]
                    or "another descent" not in prompts[0] or any("another descent" in p for p in prompts[1:])):
                return "missing the two ledges in the route details"
            ledge = 1967 if case.route == "chunzefk-mid" else 4163
            if case.result == "cancelled" and abs(trace["end_position"][2] - ledge) > 40:
                return "did not remain on the middle ledge after cancelling"
    if case.route == "puzzle-canal-high" and case.result != "unreachable":
        if (len(briefs) != len(case.choices) or "3 more descents" not in prompts[0]
                or any("A later drop" not in b for b in briefs[:3])
                or any("decide separately" not in p for p in prompts[:3])):
            return "did not explain the separate drops to the water"
        drops = [int(n) for n in re.findall(r"autowalk descent lip=.*? dropsToWater=(\d+)", log)]
        if drops != [3, 2, 1, 0][:choices]:
            return "missing a fresh takeoff check on a terrace"
        if case.result == "cancelled":
            expected = {0: trace["start_position"][2], 1: 1273, 3: 479}[choices]
            if (not trace["ended_on_ground"] or trace["min_swim_fatigue"] is not None
                    or abs(trace["end_position"][2] - expected) > 40):
                return "left the approved terrace after cancellation"
        elif not trace["ended_swimming"] or "underwater" not in prompts[-1]:
            return "missing the final descent and swim to the gate"
    if case.route in ("puzzle-canal-west", "puzzle-canal-east", "underworks"):
        if (len(prompts) != 1 or "deep water" not in briefs[0] or "underwater" not in briefs[0]
                or "Drop about" not in prompts[0]):
            return "missing the drop and underwater destination"
        if case.result == "pass":
            if trace["started_swimming"] or not trace["ended_swimming"] or "waterDescent=1" not in log:
                return "missing the checked drop from land into deep water"
            if case.route.startswith("puzzle-canal"):
                lip = re.search(r"autowalk crossing entered at [^,]+,[^,]+,([0-9.]+)", log)
                if not lip or float(lip[1]) < trace["start_position"][2] + 120:
                    return "did not climb the ramp before the drop"
            elif not trace["submerged"] or "diveTurns=1" not in log:
                return "missing the dive to the grate"
    if case.route in ("clovis-gold", "remote-crate", "overgrown-chest"):
        if not trace["ended_swimming"] or rows[-1]["submerged"] != "1":
            return "did not reach the object underwater"
        if case.route == "clovis-gold" and ("bankStep=1" not in log or trace["started_swimming"]):
            return "did not leave the ledge before turning down to the gold"
        if case.route == "remote-crate" and not trace["started_submerged"]:
            return "did not start under water and come up for air before the proposal"
        if case.route == "overgrown-chest" and ("diveTurns=1" not in log or not trace["started_swimming"]):
            return "missing the turn under the low roof"
    if case.route == "para-ad" and case.result == "pass":
        if not trace["submerged"] or not trace["ended_swimming"]:
            return "did not descend to the submerged target"
    if case.route == "gorne-railing":
        if "autowalk dry descent checked=" not in log or any(float(row["forward"]) for row in rows):
            return "expected to stay on the balcony after checking the exposed edge"
    if case.route == "lugrub":
        if ("crossing approach occupied" in log and "crossing detour on dry approach" not in log):
            return "did not rejoin the slope after meeting an actor"
        if trace["started_swimming"] or not trace["ended_swimming"] or not trace["submerged"]:
            return "missing the dry approach, swim and dive"
    if case.route == "narsis-kollop":
        if trace["started_swimming"] or not all(word in briefs[0] for word in ("deep water", "underwater")):
            return "expected an offer for the swim and the underwater destination from land"
        if case.result == "pass":
            # The shell can be in reach before the player's head goes under.
            # The test is about the intervening shoal, not submersion.
            in_channel = crossed_shoal = False
            for sample in rows:
                if sample["swimming"] == "1":
                    in_channel = True
                elif in_channel and sample["ground"] == "1":
                    crossed_shoal = True
            if not crossed_shoal or not trace["ended_swimming"] or trace["min_health"] < trace["starting_health"]:
                return "did not swim, wade, then swim to the shell without injury"
    if case.route == "vesi-kollop":
        if trace["started_swimming"] or not all(word in briefs[0] for word in ("deep water", "underwater")):
            return "expected the entire crossing from the shore"
        if case.result == "pass" and ("bankStep=1" not in log or not trace["ended_swimming"]
                                      or not trace["submerged"] or trace["min_health"] < trace["starting_health"]):
            return "did not cross the bank and reach the submerged container without injury"
    if case.route in ("baris", "vassamsi", "mudan"):
        if trace["started_submerged"]:
            return "expected a dry or surface start"
        if case.route == "baris" and trace["started_swimming"] != bool(case.start and case.start[2] < -200):
            return "wrong side of the water entry"
        if case.result == "pass":
            if not trace["submerged"] or not trace["ended_swimming"]:
                return "did not swim through to the underwater target"
            if not re.search(r"autowalk decision result=offer .*diveTurns=[1-9]", log):
                return "did not plan the underwater turns"
            if "autowalk dive remaining=0" not in log:
                return "missing the destination of the checked dive in the normal log"
        if case.result in ("cancelled", "unreachable") and any(row["swimming"] == "1" for row in rows):
            return "entered the water without agreeing to the entire crossing"
        if prompts and ("underwater" not in briefs[0] or "No automatic return" not in briefs[0]
                        or "below the surface" not in prompts[0] or "turns" not in prompts[0]):
            return "missing the separate underwater distance and depth"
    if case.route in ("vivec-dive", "pearl-dive", "pier-dive"):
        if case.route == "pearl-dive" and case.start:
            if not trace["started_submerged"] or any(row["submerged"] != "1" for row in rows):
                return "expected a submerged start and finish"
            if case.short_breath and not case.effect:
                estimate = trace["dive"]["estimates"][0]
                if (estimate["toDive"] != 0 or estimate["surface"] <= estimate["underwater"]
                        or "already underwater" not in prompts[0] or "swim straight up" not in prompts[0]):
                    return "missing the return to air from a submerged start"
                if "out of air and drowning" not in briefs[0]:
                    return "expected a warning that drowning has already started"
                arrival = re.search(r"reason=arrived .*acceptedLoss=(\S+)", log)
                if case.result == "pass" and (not arrival or float(arrival[1]) <= 0):
                    return "the underwater approach did not apply drowning damage"
        elif not trace["started_swimming"] or trace["started_submerged"]:
            return "expected a start at the water's surface"
        if case.result == "pass" and (not trace["submerged"] or not trace["ended_swimming"]):
            return "did not reach the underwater target"
        if case.result == "unreachable" and trace["submerged"]:
            return "dived despite a blocked route"
    if case.route == "terrace-dive" and "delay" in case.choices:
        if ("drown" in briefs[0] or "dive later" not in briefs[-1] or "to solid ground" not in briefs[-1]
                or abs(trace["end_position"][2] - trace["start_position"][2]) > 5 or not trace["ended_on_ground"]):
            return "did not reassess air for the later dive before stepping off the first terrace"
    elif case.route in ("terrace-dive", "rail-dive") and case.result != "unreachable":
        if case.route == "rail-dive" and "Jump over a lip" not in prompts[0]:
            return "the plan omitted the jump over the sill"
        if ("to solid ground" not in briefs[0] or "deep water" not in briefs[1] or "underwater" not in prompts[1]
                or "graph=1" not in log):
            return "expected a connected trip with a separate offer for the final swim"
        if case.result == "cancelled" and (abs(trace["end_position"][2] - 670) > 5
                                            or not trace["ended_on_ground"] or trace["min_swim_fatigue"] is not None):
            return "cancelling the plunge must leave the character dry on the dock"
    if case.route == "ministry-drop":
        if ("to solid ground" not in briefs[0] or "later drop" not in briefs[0]
                or not re.search(r"blockedDrops=[1-9]", log)):
            return "the platform should block a direct plunge and require a separate landing"
        if case.result == "death" and (trace["ended_swimming"] or trace["end_position"][2] <= 0):
            return "expected impact on the intermediate platform, before any swim"
        if case.result == "pass" and ("deep water" not in briefs[1] or not trace["submerged"]
                                      or trace["min_health"] < trace["starting_health"]):
            return "expected a protected landing and a separate decision to swim to the grate"
    if case.route in ("lava-drop", "drop-lava"):
        first, second = (0, 1) if case.route == "lava-drop" else (1, 0)
        if "Lava" not in prompts[first] or "damage" not in prompts[first] or "Drop about" not in prompts[second]:
            return "expected separate terrain and descent decisions in travel order"
        if not trace["ended_on_ground"] or trace["ended_swimming"]:
            return "did not stop on solid ground"
        if case.result == "cancelled" and trace["min_health"] < trace["starting_health"]:
            return "touched the lava after cancelling"
    if case.route in ("lava", "lava-contact") and not case.health:
        if not briefs or len(prompts) != len(briefs):
            return "missing terrain decisions"
        for brief, prompt in zip(briefs, prompts):
            cost = r"Lava .*Estimated damage about (\d+) health\. Current health (\d+)\."
            found = re.search(cost, brief)
            if not found or found[0] not in prompt or int(found[1]) <= 0 or int(found[2]) <= 0:
                return "missing terrain cost or current health"
            if "Damage depends on how long" not in prompt:
                return "missing terrain uncertainty"
        approved = re.findall(r"autowalk crossing confirmed damage=([0-9.]+)", log)
        if not approved or any(math.ceil(float(value)) != int(re.search(cost, brief)[1])
                               for value, brief in zip(approved, briefs)):
            return "announced lava cost differs from the approved damage estimate"
        if case.route == "lava-contact":
            loss = trace["starting_health"] - trace["min_health"]
            if not 0 < loss <= int(re.search(cost, briefs[0])[1]) or "hazard-arrest" in log:
                return "missing actual lava damage within the confirmed estimate"
            if int(re.search(cost, briefs[1])[2]) != int(trace["min_health"]):
                return "second warning did not reflect the damage already taken"
        # A single missing crate row exposes about 60 units of lava. The
        # footprint extends about 41 units either way. The 8-unit samples
        # cover 144 units, which costs 26.04 health with the entry margin.
        elif "Estimated damage about 27 health. Current health 51." not in briefs[0]:
            return "incorrect first lava estimate or current health"
    if case.route == "lava" and (not trace["ended_on_ground"] or trace["ended_swimming"]):
        return "did not stop on solid ground"
    if prompts and case.effect in ("SlowFall", "WaterBreathing", "Levitate"):
        label = {"SlowFall": "Slowfall", "WaterBreathing": "Water Breathing", "Levitate": "Levitation"}[case.effect]
        relevant = prompts[-1] if case.effect == "WaterBreathing" and not case.duration else prompts[0]
        if f"{label} is active" not in relevant:
            return f"missing {label} warning"
    if case.route == "dive" and case.effect == "WaterWalking" and "CrossingCannotDive" not in log:
        return "missing Water Walking refusal"
    # Some cases deliberately unpause to replace a spell or move a
    # crate. All ordinary decisions must hold from the first announcement.
    if "advance" not in case.choices and (changed := prompt_change(rows)):
        return f"{changed} changed while paused"
    continuous = case.effect == "change" or case.route in ("late-detour", "late-gap")
    error = check_holds(rows, len(briefs) - int(continuous), attack="autowalk approach hit" in log)
    if error:
        return error
    if log.count("autowalk test closed HUD during swim") != case.choices.count("hud"):
        return "missing HUD pause and resume while swimming"
    if log.count("autowalk crossing confirmed") != choices:
        return "unexpected confirmation"
    if len(trace["jumps"]) != case.jumps or "autowalk step-charge" in log:
        return "unexpected jump or step recovery"
    if case.route == "slip":
        if rows[-1]["submerged"] != "0":
            return "still submerged after the unexpected entry"
        return ""
    if case.route == "acid-start":
        paused = [row for row in rows if row["prompt"] == "1"]
        if (not paused or "Acid" not in briefs[0] or "rate is unknown" not in prompts[0]
                or "already on damaging ground" not in briefs[0] or "confirm or cancel" not in briefs[0]):
            return "missing the warning on an active damaging surface"
        if case.result == "stopped":
            loss = float(paused[-1]["health"]) - trace["min_health"]
            accepted = re.search(r"autowalk crossing completed .* acceptedLoss=(\S+)", log)
            if ("reason=one-way-complete" not in log or "hazard-arrest" in log or not accepted
                    or loss <= 0 or abs(loss - float(accepted[1])) > 0.01):
                return "damage must resume after confirming from the hazardous surface"
        elif "crossing entered" in log or trace["max_displacement"] > 1:
            return "cancelling on a hazard must release the character in place"
        return ""
    if case.route in ("wider-field", "steady-field"):
        estimates = [int(n) for n in re.findall(r"Estimated damage about (\d+) health", " ".join(briefs))]
        if (len(estimates) != len(briefs) or estimates[0] >= case.health or "likely to kill" in briefs[0]
                or "hazard-arrest" in log or "CrossingTerrainChanged" in log):
            return "expected a nonlethal estimate for the original tile with a clear exit"
        if case.route == "wider-field":
            if (not log.find("autowalk crossing confirmed") < log.find("Crossing field widened")
                    < log.find("autowalk crossing changed reason=CrossingRiskRevised")
                    or estimates[1] < case.health or "risk has changed" not in briefs[1]
                    or "likely to kill" not in briefs[1] or "already on damaging ground" in briefs[1]):
                return "missing a newly lethal warning before stepping onto the wider part of the tile"
            if case.result == "cancelled":
                if "autowalk crossing entered" in log or trace["min_health"] < case.health:
                    return "stepped onto the wider field after cancelling"
                return ""
            spans = [float(s) for s in re.findall(r"autowalk crossing confirmed .*? field=(\S+)", log)]
            if len(spans) != 2 or spans[1] <= spans[0] or "risk=fatal-terrain" not in log:
                return "the new confirmation did not record the longer exposure"
        if (not log.rfind("autowalk crossing confirmed") < log.find("autowalk crossing entered")
                or log.count("autowalk crossing completed") != 1 or trace["min_health"] >= case.health):
            return "expected a single crossing with damage after approval"
        return ""
    if case.route == "moving-field":
        if ("Crossing field moved" not in log or "risk has changed" not in briefs[1]
                or "CrossingTerrainChanged" not in log or "already on damaging ground" in briefs[1]
                or not all("Lava" in brief for brief in briefs) or "hazard-arrest" in log):
            return "missing a fresh decision when the same tile covers the expected dry exit"
        if case.result == "cancelled":
            if "autowalk crossing entered" in log or trace["min_health"] < trace["starting_health"]:
                return "walked onto the displaced tile despite cancellation"
        elif not (log.rfind("autowalk crossing confirmed") < log.find("autowalk crossing entered")
                  and log.count("autowalk crossing completed") == 1 and trace["min_health"] < trace["starting_health"]):
            return "expected one traversal of the moved field after the new confirmation"
        return ""
    if case.route == "changed-field":
        if ("Crossing field replaced" not in log or len(briefs) != 2 or "Lava" not in briefs[0]
                or "Acid" in briefs[0] or "Acid" not in briefs[1] or "rate is unknown" not in prompts[1]
                or "risk has changed" not in briefs[1] or "You may die" not in briefs[1] or "hazard-arrest" in log):
            return "the replacement field needs its own warning and a fresh choice"
        if case.result == "cancelled":
            if "autowalk crossing entered" in log or trace["min_health"] < trace["starting_health"]:
                return "stepped onto the new field despite cancellation"
        elif not (log.rfind("autowalk crossing confirmed") < log.find("autowalk crossing entered")
                  and "unknownRate=1" in log and trace["min_health"] < trace["starting_health"]):
            return "expected real damage from the newly approved field"
        return ""
    if case.route in ("late-landing", "late-gap-lava"):
        if ("Crossing landing changed" not in log or "Lava" in briefs[0] or "Lava" not in briefs[1]
                or "risk has changed" not in briefs[1] or "likely to kill" not in briefs[1]
                or "20 health each second" not in prompts[1] or "hazard-arrest" in log):
            return "missing a fresh decision for newly damaging ground on the landing"
        if case.result == "cancelled":
            if "autowalk crossing entered" in log or trace["min_health"] < case.health or trace["jumps"]:
                return "moved onto the changed landing after cancellation"
        elif not log.rfind("autowalk crossing offered") < log.rfind("autowalk crossing confirmed") < log.find(
                "autowalk crossing entered"):
            return "entered the new hazard before confirming its cost"
        return ""
    if case.route == "late-lava":
        if ("Crossing field appeared" not in log or "Lava" not in briefs[0] or "damage" not in prompts[0]
                or trace["max_displacement"] < 100 or "hazard-arrest" in log):
            return "did not stop to offer the damaging surface that appeared during the walk"
        if log.count("autowalk crossing entered") != choices or log.count("autowalk crossing completed") != choices:
            return "the new field did not respect the decision"
        if (trace["min_health"] < trace["starting_health"]) != bool(choices):
            return "expected damage only after approving the new field"
        return ""
    if case.route in ("late-detour", "late-gap"):
        crossing = "Lava" if case.route == "late-detour" else "Jump a gap"
        if ("Crossing detour opened" not in log or "walking route" in briefs[0] or "walking route" not in briefs[1]
                or any(crossing not in warning for warning in briefs + prompts)):
            return "a new walking route must leave the original crossing available"
        if case.result == "cancelled" and trace["max_displacement"] > 1:
            return "moved before confirmation of the original crossing"
        if "walk-around" in case.choices:
            if ("autowalk test requested walking alternative" not in log
                    or trace["min_health"] < trace["starting_health"] or not trace["ended_on_ground"]
                    or trace["jumps"] or not any(abs(float(r["x"]) - float(rows[0]["x"])) > 100 for r in rows)):
                return "did not walk around the crossing after cancelling and pressing Shift and Enter"
        if log.count("autowalk crossing entered") != choices or log.count("autowalk crossing completed") != choices:
            return "did not respect the choice between crossing and walking"
        return ""
    if case.route == "attack":
        if ("Crossing attack" not in log or "autowalk approach hit" not in log or "In combat" not in briefs[1]
                or "risk has changed" not in briefs[1] or "hazard-arrest" in log):
            return "missing the revised warning after an attack on approach"
        if log.count("crossing entered") != int(case.result == "pass"):
            return "the original approval survived a new attack"
        return ""
    if case.route == "tall-terraces":
        if case.effect == "long" and case.result == "cancelled":
            if (trace["min_health"] < case.health or "fall could cost" in briefs[0]
                    or "Slowfall is active" not in prompts[0]
                    or "risk has changed" not in briefs[1] or "later fall" not in briefs[1]
                    or "likely to kill" not in briefs[1] or "second fall could cost" not in prompts[1]
                    or "First go" in prompts[1]):
                return "missing a new warning at the first edge when only the later fall loses protection"
            drops = case.choices.count("confirm")
            if (log.count("autowalk crossing entered") != drops
                    or abs(trace["end_position"][2] - (1050 if drops else 1720)) > 5):
                return "the revised choice did not stop on the expected terrace"
            return ""
        if ("first of two" not in briefs[0].lower() or log.count("crossing entered") != choices
                or "fall-arrest" in log or "hazard-arrest" in log):
            return "missing separate decisions and takeoffs on a two-drop route"
        if case.effect in ("SlowFall", "long"):
            if (not all("Slowfall is active" in p for p in prompts) or "fall could cost" in " ".join(prompts)
                    or "likely to kill" in " ".join(briefs) or trace["min_health"] < case.health):
                return "the lasting effect did not protect both descents"
            return ""
        if ("second fall could cost" not in prompts[0] or "risk=fatal-series" not in log
                or "fall is likely to kill" not in briefs[1] or trace["min_health"] >= case.health):
            return "expected a combined estimate, damage, and a fresh choice on the middle terrace"
        if case.effect == "Jump" and "Jump may expire" not in briefs[0]:
            return "the first decision omitted the expiry before landing"
        if case.result == "cancelled" and abs(trace["end_position"][2] - 1050) > 5:
            return "did not stay on the middle terrace after cancelling the second fall"
        if case.result == "death" and (trace["min_health"] > 0 or log.count("crossing completed") != 1):
            return "expected to die on the second landing"
        return ""
    if case.jumps and any("Jump over a lip" in message for message in prompts):
        # The last queued approach input can move the actor even after
        # forward is released. Require an actual stop before the jump.
        index = next(i for i, row in enumerate(rows) if row["jump"] == "1")
        before, jump = rows[index - 1], rows[index]
        if (not index or before["ground"] != "1" or float(before["forward"]) or float(before["side"])
                or any(abs(float(jump[k]) - float(before[k])) > 0.02 for k in ("x", "y", "z"))):
            return "standing jump started before the character came to rest"
        # The threshold can change during ascent. Use the measurement
        # at the first push rather than the estimate from the jump frame.
        if case.result == "pass":
            match = re.search(r"autowalk advancing over sill threshold=(\S+) height=(\S+) delay=(\S+)", log)
            if not match:
                return "missing the height and delay at the start of forward movement"
            threshold, height, delay = map(float, match.groups())
            if not (0 < threshold <= height + 0.02 and delay > 0):
                return "started pushing forward too early on the standing jump"
    if choices == 0 and case.result != "pass" and trace["max_displacement"] > 1:
        return "moved without consent"
    if case.route in ("para-ad", "broken-broadsword"):
        dive = trace.get("dive")
        if not dive or not prompts or "ordinary breath" not in prompts[0] or "surface yourself" not in briefs[0]:
            return "missing the dive forecast or manual return instructions"
        estimate = dive["estimates"][0]
        if (min(estimate["toDive"], estimate["underwater"], estimate["surface"], estimate["breath"]) <= 0
                or bool(estimate["shortOfAir"]) != ("drown" in briefs[0])):
            return "the dive estimate and first warning disagree"
        if case.expect_drowning:
            lost = trace["starting_health"] - trace["min_health"]
            accepted = re.search(r"autowalk crossing completed .* acceptedLoss=(\S+)", log)
            drowned = sum(map(float, re.findall(r"walk trace event=.*? drowning=(\S+)", log)))
            if (not accepted or not 0 < lost < trace["starting_health"] or abs(float(accepted[1]) - lost) > 0.02
                    or abs(drowned - lost) > 0.02 or "risk=fatal-dive" not in log or dive["breath_left"] > 0
                    or rows[-1]["active"] != "0" or rows[-1]["arrived"] != "1"):
                return "expected arrival and release after accepted drowning damage"
            if any(float(row["health"]) + 0.02 < trace["starting_health"]
                   and (row["submerged"] != "1" or float(row["breath"]) > 0) for row in rows):
                return "lost health before running out of air underwater"
        if case.health and case.result == "pass":
            lethal_return = estimate["damage"] <= case.health - 1 < estimate["roundTripDamage"]
            if lethal_return != ("risk=fatal-return" in log):
                return "the accepted return risk disagrees with the separate drowning estimates"
        if case.duration and f"Crossing effect applied\tWaterBreathing\t{case.duration}\t" not in log:
            return "missing timed Water Breathing"
        # A saved character may also have longer or permanent protection.
        # Check the measured effect, including on the no-added-spell replay.
        breathing = estimate["breathing"]
        if breathing == "permanent":
            if estimate["coverage"] != breathing or estimate["shortOfAir"]:
                return "missed permanent Water Breathing"
        else:
            if case.duration and not breathing:
                return "missing active Water Breathing at the first warning"
            cover = max(0, breathing - estimate["toDive"])
            if abs(estimate["coverage"] - cover) > 0.01:
                return "the dive budget counted spell time spent on the approach"
            if case.duration == 12 and breathing <= case.duration and (cover or not estimate["shortOfAir"]):
                return "the short spell incorrectly protected the return"
            if case.duration in (25, 70) and breathing <= case.duration:
                if not 0 < cover < estimate["underwater"] + estimate["surface"] or estimate["shortOfAir"]:
                    return "partial spell coverage and ordinary breath together should cover the return"
            if case.duration == 180 and (cover < estimate["underwater"] + estimate["surface"]
                                         or estimate["shortOfAir"]):
                return "missed sufficient Water Breathing coverage"
        if case.result == "pass" and (dive.get("approach_seconds", 0) <= 0 or dive.get("dive_seconds", 0) <= 0
                                      or dive.get("submerged_seconds", 0) <= 0 or "autowalk surfacing" in log):
            return "the confirmed swim and dive must end at the submerged target"
    if case.warning or case.route == "broken-broadsword":
        if "hazard-arrest" in log or "fall-arrest" in log:
            return "accepted damage interrupted the crossing"
        if case.effect == "Jump" and ("Jump may expire" not in briefs[0] or "Jump is active" not in prompts[0]):
            return "did not disclose the short-lived Jump effect"
        if case.route in ("acid", "adjoining"):
            if case.route == "adjoining" and any("Lava and Acid" not in msg for msg in briefs + prompts):
                return "missing a damage source on an uninterrupted field"
            if any("Acid" not in msg or "rate is unknown" not in msg or "0 health" in msg for msg in briefs + prompts):
                return "presented unknown scripted damage as a number"
            if choices and ("unknownRate=1" not in log or trace["min_health"] >= trace["starting_health"]):
                return "did not cross the variable-rate field and take normal damage"
            if not choices and trace["min_health"] < trace["starting_health"]:
                return "took scripted damage without confirmation"
        if case.route in ("lava-landing", "lava-end", "gap-lava"):
            contact = "land on Lava" if case.route == "gap-lava" else "stops on Lava"
            if contact not in briefs[0] or "20 health each second" not in prompts[0]:
                return "missing the cost of remaining on the hazardous ground"
            if case.route == "gap-lava" and "Jump a gap" not in prompts[0]:
                return "missing the jump onto the damaging surface"
            if case.route == "lava-landing" and "Drop about" not in prompts[0]:
                return "missing the drop onto the damaging surface"
            if choices and ("stopDamagePerSecond=20" not in log or trace["min_health"] >= trace["starting_health"]):
                return "missing the approved terrain damage"
            if case.result == "stopped" and ("reason=one-way-complete" not in log or not trace["ended_on_ground"]):
                return "did not stop on the approved tile"
        if case.route == "side-isolated":
            if any("stops in the water" not in msg or "far bank" in msg or "could drown" not in msg
                   for msg in briefs + prompts):
                return "promised a way ashore on a one-way plunge"
            if case.effect == "expire" and ("Water Walking may end" not in briefs[0]
                                            or "continuing checked swim after expected expiry" not in log):
                return "did not resume the water landing after the disclosed expiry"
            if case.effect == "dispel" and ("Crossing dispelled" not in log or "risk has changed" not in briefs[1]
                                            or "resume=1 oneWay=1" not in log):
                return "confirmation lost the revised one-way swim"
            if case.effect and (log.count("autowalk crossing completed") != 1 or rows[-1]["active"] != "0"
                                or rows[-1]["arrived"] != "0" or float(rows[-1]["forward"]) or float(rows[-1]["side"])
                                or abs(trace["end_position"][1] + 75931) > 30):
                return "did not release movement at the water landing"
            if case.result == "stopped" and ("reason=one-way-complete" not in log or not trace["ended_swimming"]
                                             or "autowalk surfacing" in log):
                return "did not stop after the approved water landing"
        if case.route == "isolated":
            if "oneWay=1" not in log or "This crossing only" not in briefs[0]:
                return "missing the one-way crossing choice"
            if case.result == "stopped" and ("crossing completed" not in log
                                             or abs(trace["end_position"][2] - 380) > 5):
                return "did not finish on the isolated platform"
        if case.route in ("detour", "choice-lava"):
            if "walking route" not in briefs[0]:
                return "did not explain how to choose the walk around the hazard"
            if "walk-around" in case.choices:
                if ("autowalk test requested walking alternative" not in log
                        or trace["min_health"] < trace["starting_health"] or "autowalk crossing entered" in log):
                    return "walking around the lethal field did not keep the player clear"
                return ""
            if case.result == "stopped" and ("crossing completed" not in log or "oneWay=1" not in log
                                             or trace["end_position"][1] <= -75800):
                return "did not reach the other side of the requested tile"
        if case.effect == "Levitate" and case.duration:
            if "flight ended committed=" not in log or case.result == "pass" and "crossing completed" not in log:
                return "the disclosed loss of flight did not lead to an ordinary landing"
            if case.route == "high" and trace["min_health"] >= trace["starting_health"]:
                return "missing impact damage after loss of Levitation"
            if case.route == "dive" and not trace["submerged"]:
                return "did not dive after Levitation expired"
        if case.effect == "collapse":
            if ("Crossing fatigue collapse" not in log or "collapse and die" not in briefs[0]
                    or trace["min_breath"] > 0 or trace["min_fatigue"] >= 0 or not trace["ended_swimming"]
                    or "autowalk diving" in log or "autowalk surfacing" in log):
                return "missing drowning due to exhaustion during the agreed surface swim"
        if case.fatigue == 1 and case.result == "pass" and trace["min_swim_fatigue"] is None:
            return "exhaustion prevented the approved crossing"
        if "interrupt" in case.choices:
            if rows[-1]["active"] != "0" or "autowalk interrupted by movement" not in log:
                return "manual movement did not release auto-walk"
            if case.route == "high":
                free = [row for row in rows if row["active"] == "0" and row["ground"] == "0"]
                if not free or float(free[0]["z"]) - trace["end_position"][2] < 500 or any(
                        float(r["forward"]) or float(r["side"]) for r in free):
                    return "the fall did not continue freely after interruption"
            elif not trace["submerged"]:
                return "manual movement did not end the dive"
        if case.result == "death":
            if trace["min_health"] > 0 or "autowalk crossing entered" not in log:
                return "missing commitment or lethal damage"
            if case.route in ("high", "ebon-pearl") and trace["start_position"][2] - trace["end_position"][2] < 500:
                return "death did not follow the expected drop"
            if case.route == "para-ad" and (trace["min_breath"] > 0 or "autowalk diving" not in log):
                return "expected actual drowning"
        if case.warning.startswith("drown"):
            if "autowalk dive estimate" not in log or "ordinary breath" not in prompts[0]:
                return "missing dive budget"
            if case.result == "pass" and not trace["submerged"]:
                return "did not dive"
        return ""
    if "delay" in case.choices or "long-delay" in case.choices:
        loss = trace["starting_health"] - trace["min_health"]
        if case.result == "pass" and case.route == "ebon-kreshweed":
            # A conservative forecast can outlast the actual fall. The spell
            # can still be active when the character touches the hillside.
            estimate = re.search(r"fall could cost about (\d+) health", prompts[-1])
            if not estimate or not loss <= int(estimate[1]) < trace["starting_health"]:
                return "landing outside the revised risk"
        elif case.result == "death":
            if trace["min_health"] > 0 or "fall-arrest" in log or "hazard-arrest" in log:
                return "confirmed lethal drop did not proceed to impact"
        elif loss > 0:
            return "unexpected damage after the hold"
        if case.result in ("pass", "death"):
            changed = log.find("autowalk crossing changed reason=CrossingRiskRevised")
            confirmed = log.rfind("autowalk crossing confirmed")
            if not 0 < changed < confirmed < log.find("autowalk crossing entered"):
                return "did not wait for renewed approval"
        elif "autowalk crossing entered" in log:
            return "entered the crossing or took damage under stale approval"
        if case.route in ("dive", "terrace-dive"):
            consequence = "Levitation may end" if case.effect == "Levitate" else "drown"
            if "risk has changed" not in briefs[-1] or consequence not in briefs[-1]:
                return "missing the new risk before entry"
            return ""
        if "Slowfall is active" not in prompts[0] or "may run out" in prompts[0] or "fall could cost" in briefs[0]:
            return "initial approval did not rely on Slowfall"
        if case.health and "fall is likely to kill" not in briefs[-1]:
            return "missing lethal warning on the revised descent"
        if ("revised=1" not in log or "risk has changed" not in briefs[-1]
                or "delay" in case.choices and "Slowfall may expire" not in briefs[-1]
                or "long-delay" in case.choices and "Slowfall is active" in prompts[-1]
                or case.route != "drop" and any("fall could cost" not in msg for msg in (briefs[-1], prompts[-1]))):
            return "missing a revised warning at takeoff"
        return ""
    # Reassessing a spell resumes the same crossing. Two separate lava
    # tiles instead require two distinct entries and two complete handoffs.
    crossings = choices - int(case.effect in ("cast", "wade"))
    if (prompts and not case.start and case.route in ("ebon-kreshweed", "side", "far-side", "side-collapse")
            and "different edge" not in prompts[0]):
        return "missing warning about the indirect approach"
    if case.route in ("collapse", "side-collapse"):
        if "reason=CrossingLandingChanged" not in log:
            return "did not identify the missing landing"
        if ("Crossing landing removed" not in log or "autowalk crossing entered" in log
                or trace["end_position"][2] < trace["start_position"][2] - 5
                or not trace["ended_on_ground"] or trace["min_swim_fatigue"] is not None):
            return "did not stop on the approach when the landing disappeared"
        return ""
    # A crossing resumed while swimming never leaves land a second time.
    entries = max(0, crossings - int(trace["started_swimming"]))
    if log.count("autowalk crossing entered") != entries:
        return "unexpected entry count"
    if case.effect == "hit":
        if ("Crossing unrelated damage" not in log or "hazard-arrest" not in log
                or trace["end_position"][2] < trace["start_position"][2] - 10):
            return "unrelated damage should still return the player to safe ground"
        return ""
    if log.count("autowalk crossing completed") != crossings:
        return "missing handoff to ordinary navigation"
    if stale and "autowalk crossing changed" not in log:
        return "missing rejection of a stale confirmation"
    if case.obstruct:
        obstacle = log.find("Crossing obstructed")
        if not log.find("autowalk crossing offered") < obstacle < log.find("autowalk crossing changed"):
            return "obstruction was not introduced during the warning"
    if case.effect == "long":
        if ("Slowfall is active" not in prompts[0] or "seconds left" not in prompts[0]
                or "fall could cost" in prompts[0] or trace["min_health"] < trace["starting_health"]):
            return "expected Slowfall protection through the descent"
    elif case.effect in ("spell", "healthy"):
        if case.effect == "spell" and not all(
                word in prompts[0] for word in ("Slowfall is active", "seconds left", "may run out")):
            return "missing timed Slowfall warning"
        if case.effect == "healthy" and ("Slowfall" in briefs[0] + prompts[0] or "health" not in briefs[0]):
            return "expected an unprotected descent with a damage warning"
        warning = re.search(r"fall could cost about (\d+) health", prompts[0])
        if not warning or not 0 < int(warning[1]) < trace["starting_health"]:
            return "missing survivable damage estimate"
        if trace["starting_health"] - trace["min_health"] > int(warning[1]):
            return "landing exceeded the announced damage"
        if case.result == "pass":
            for row in rows:
                if row["swimming"] == "1":
                    return "entered the water without landing on the hillside"
                if row["ground"] == "1" and 800 < float(row["z"]) < 1600:
                    break
            else:
                return "missing intermediate landing"
    elif case.route in ("bosara-barracks", "massunat"):
        if case.route == "massunat":
            if ("Jump over a lip" not in prompts[0] or "Includes a jump" not in briefs[0]
                    or "First of two descents" not in briefs[0] or "second fall could cost" not in prompts[0]
                    or "Includes a jump" in briefs[-1]):
                return "missing the standing jump or the warning of a second drop"
            if case.result == "cancelled" and abs(trace["end_position"][2] - 8126) > 40:
                return "did not stop after the first jump"
        warnings = re.findall(r"The fall could cost about (\d+) health", " ".join(briefs[:choices]))
        loss = trace["starting_health"] - trace["min_health"]
        if (not case.start and not warnings) or loss > sum(map(int, warnings)):
            return "lost more health than announced for the approved drops"
    elif case.route == "nasinammu":
        if not case.start and "second fall could cost" not in prompts[0]:
            return "the first decision omitted the injury risk on the far ledge"
        estimate = re.search(r"fall could cost about (\d+) health", briefs[-1])
        if not estimate or "fall could cost" not in prompts[-1]:
            return "missing the damage estimate at the steep ledge"
        loss = trace["starting_health"] - trace["min_health"]
        if loss > int(estimate[1]) or (case.result != "pass" and loss > 0):
            return "unapproved or excessive landing damage"
        if case.obstruct:
            if ("autowalk crossing changed reason=CrossingChanged new proposal=0" not in log
                    or not re.search(
                        r"autowalk rechecked dry descent paths=3 forecasts=2 landings=2 joined=[12] connected=0", log)):
                return "did not reject the blocked door beyond the second landing"
            if any(float(row["forward"]) or float(row["side"]) for row in rows):
                return "tried to move after the onward walk was blocked"
    elif case.route in ("tel-mothrivra", "tel-muthada"):
        if (not case.start and "First of two descents" not in briefs[0]
                or log.count("dryDescent=1") != choices or log.count("autowalk crossing completed") != choices):
            return "missing a separately approved descent"
        if case.route == "tel-muthada" and not case.start and "second fall could cost" not in briefs[0]:
            return "the first decision omitted the danger below the terrace"
        if case.result == "cancelled" and abs(trace["end_position"][2] - 5612) > 40:
            return "did not stop on the terrace"
        warnings = re.findall(r"The fall could cost about (\d+) health", " ".join(briefs[:choices]))
        if trace["starting_health"] - trace["min_health"] > sum(map(int, warnings)):
            return "exceeded the approved damage on the terrace"
        if case.route == "tel-mothrivra" and case.result == "pass" and "autowalk long detour" not in log:
            return "missing the detour around the hill"
    elif case.route in ("koranyon", "oran-manor"):
        if (not all("Jump over a lip" in prompt for prompt in prompts)
                or not all("Includes a jump" in b and "fall could cost" in b for b in briefs)):
            return "missing the jump or the injury warning"
        if case.route == "oran-manor" and ("First of two descents" not in briefs[0]
                                            or "second fall could cost" not in prompts[0]):
            return "missing the danger on the second ledge"
        if log.count("dryDescent=1") != choices or log.count("autowalk crossing completed") != choices:
            return "missing the approved takeoff and landing"
        warnings = re.findall(r"The fall could cost about (\d+) health", " ".join(briefs[:choices]))
        if len(warnings) != choices or trace["starting_health"] - trace["min_health"] > sum(map(int, warnings)):
            return "landing exceeded the confirmed estimate"
    elif case.route == "hlerynhul":
        if ("Jump over a lip" not in prompts[0] or log.count("autowalk crossing completed") != 1
                or trace["min_swim_fatigue"] is not None or not trace["ended_on_ground"]
                or trace["min_health"] < trace["starting_health"]):
            return "expected one standing jump to a dry landing without injury"
    elif case.route == "hlormaren":
        if ("Jump over a lip" not in prompts[0] or log.count("autowalk crossing completed") != 2
                or trace["min_swim_fatigue"] is not None or not trace["ended_on_ground"]):
            return "expected a standing jump and two separate landings on dry ground"
        estimates = re.findall(r"fall could cost about (\d+) health", " ".join(prompts))
        if trace["starting_health"] - trace["min_health"] > sum(map(int, estimates)):
            return "the two landings cost more health than announced"
    elif case.route == "tel-aruhn-entry":
        if not re.search(r"deflectedApproaches=[1-9]", log) or log.count("autowalk crossing completed") != 1:
            return "did not avoid the blocked ledge and make one descent"
        estimate = re.search(r"fall could cost about (\d+) health", briefs[0])
        if not estimate or not 0 < trace["starting_health"] - trace["min_health"] <= int(estimate[1]):
            return "expected a landing within the announced damage estimate"
    elif case.route == "guard-tower":
        estimate = re.search(r"fall could cost about (\d+) health", prompts[0])
        if (not estimate or "decide separately whether to dive" not in prompts[0]
                or "dive near it" in prompts[0] or "dive near it" not in prompts[1]
                or "underwater" not in briefs[1] or not trace["submerged"]):
            return "expected a fall warning with advance notice of a separately confirmed dive"
        if not 0 < trace["starting_health"] - trace["min_health"] <= int(estimate[1]):
            return "expected a landing within the announced damage estimate"
        if case.effect == "WaterBreathing":
            estimates = trace["dive"]["estimates"]
            if len(estimates) != 2 or any(e["coverage"] < e["underwater"] + e["surface"] for e in estimates):
                return "the forecast missed sufficient spell time for the later dive"
    elif case.route == "high" and not case.effect and not case.health:
        if trace["starting_health"] - trace["min_health"] < 10 or "fall could cost" not in prompts[0]:
            return "missing warning or expected landing damage"
    elif case.route not in ("lava", "lava-contact", "lava-drop", "drop-lava") and trace["min_health"] < trace["starting_health"]:
        return "unexpected damage"
    if trace["min_breath"] <= 0 or "hazard-arrest" in log or "fall-arrest" in log:
        return "out of air or caught by a safety arrest"
    if case.effect == "expire":
        if "seconds left" not in prompts[0] or "Water Walking may end" not in briefs[0]:
            return "missing spell expiry warning"
        if trace["min_swim_fatigue"] is None or "continuing checked swim after expected expiry" not in log:
            return "did not continue the approved swim when Water Walking expired"
    if case.effect and "Crossing effect applied" not in log:
        return "effect fixture did not run"
    if case.effect == "WaterWalking" and case.result == "pass":
        if trace["min_swim_fatigue"] is not None or not any("Water Walking" in line for line in prompts):
            return "Water Walking did not keep the player above the water"
    if case.effect in ("cast", "wade"):
        walking = ["Water Walking" in line for line in prompts]
        if walking != [case.effect != "cast", case.effect == "cast"]:
            return "missing change of water movement"
    if case.effect == "shore":
        if ("Crossing wade" not in log or "autowalk walkable exit after effect change" not in log
                or trace["min_swim_fatigue"] is not None or "Water Walking" not in prompts[0]):
            return "did not walk to the bank after losing Water Walking in the shallows"
    if case.effect == "wade":
        grounded = any(row["prompt"] == "1" and row["ground"] == "1" and row["swimming"] == "0"
                       and float(row["z"]) < -10 for row in rows)
        if not grounded or "Crossing wade" not in log:
            return "did not ask for fresh approval from shallow water"
    if case.fatigue < 200:
        paced = [r for r in rows if r["swimming"] == "1" and r["running"] == "0" and float(r["forward"]) > 0]
        if float(rows[0]["fatigue"]) > case.fatigue + 5 or len(paced) < 5 or (trace["min_swim_fatigue"] or 0) <= 5:
            return "did not conserve fatigue on the surface swim"
    if case.route in ("side", "far-side") and case.result == "pass":
        reached_side = any(float(row["x"]) > 36260 and float(row["z"]) < 400 and row["ground"] == "1"
                           for row in rows)
        if not reached_side or trace["min_swim_fatigue"] is not None or not trace["ended_on_ground"]:
            return "did not land on the side walkway and return to the goal on dry ground"
    if case.effect == "restart" and case.start and case.start[2] < 0:
        if not prompts or "Swim about" not in prompts[0] or "Descend" in prompts[0] or "Jump" in prompts[0]:
            return "expected just the remaining swim to shore"
    elif case.effect == "restart" and case.start:
        if not prompts or "steep slope" not in prompts[0] or "Slowfall" in prompts[0] or "Jump" in prompts[0]:
            return "expected a fresh slope warning without a jump or active Slowfall"
    elif case.route == "ebon-kreshweed" and case.result == "pass":
        takeoff = trace["jumps"][0]["input"]
        start = trace["start_position"]
        if (math.hypot(float(takeoff["x"]) - start[0], float(takeoff["y"]) - start[1]) < 600
                or "steep slope" not in prompts[0] or "Swim about" not in prompts[0]):
            return "expected a walk to another ledge before the announced descent and swim"
    if case.route == "vivec-swim":
        if not trace["started_swimming"] or not prompts or "Swim about" not in prompts[0]:
            return "missing the swim from below the Plaza"
        if case.result == "pass" and (trace["shore_seconds"] is None or trace["shore_fatigue"] <= 0):
            return "did not swim to shore with fatigue remaining"
    if case.route == "tomb-grotto" and (not prompts or "Swim about" not in prompts[0]):
        return "missing swim from the tomb to the grotto"
    if case.result == "pass" and case.route in (
            "gol-grotto", "vivec-island", "ebon-kreshweed", "tomb-grotto", "vivec-swim"):
        if trace["ended_swimming"] or not trace["ended_on_ground"]:
            return "did not reach land"
        if case.effect == "Levitate" and ("Fly about" not in prompts[0] or trace["min_swim_fatigue"] is not None):
            return "did not fly above the water"
        if case.effect not in ("WaterWalking", "Levitate", "shore") and trace["min_swim_fatigue"] is None:
            return "did not exercise swimming"
    if case.result == "pass" and case.route in (
            "dive", "terrace-dive", "rail-dive", "high-water", "ebon-pearl", "canal-dive", "arena-dive",
            "plantation", "guard-tower"):
        if case.route in ("canal-dive", "arena-dive"):
            # A submerged grate can support the player's feet in the last
            # frame. The engine checks activation reach for the exact door.
            if (trace["min_swim_fatigue"] is None or trace["end_position"][2] >= 0
                    or not (trace["ended_swimming"] or trace["ended_on_ground"])):
                return "did not swim to the submerged grate"
        elif not trace["ended_swimming"] and case.effect != "Levitate":
            return "did not reach the submerged target"
        if case.effect == "Levitate" and "Fly down" not in prompts[0]:
            return "missing flight warning"
        if not any("underwater" in line for line in prompts):
            return "missing dive warning"
    if case.route == "saltrice" and ("Swim about" not in prompts[0] or trace["min_swim_fatigue"] is None):
        return "expected a single swim to reach the Saltrice"
    if case.route in ("ahemmusa", "ferila"):
        if (trace["min_swim_fatigue"] is None or log.count("autowalk crossing completed") != choices
                or trace["ended_on_ground"] != (case.route == "ferila")):
            return "expected each approved crossing to complete and reach the correct door"
    if case.route == "gol-grotto" and "autowalk rejected unsupported link" not in log:
        return "did not exercise rejection of the unsafe pathgrid link"
    return ""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cases", choices=CASES, nargs="+", default=list(CASES))
    parser.add_argument("--engine", type=Path, default=DEFAULT_ENGINE)
    parser.add_argument("--output", type=Path, default=ROOT / "build-autowalk")
    parser.add_argument("--shape", choices=("off0", "off1", "off2"), default="off1")
    parser.add_argument("--visible", action="store_true")
    parser.add_argument("--measure-return", action="store_true",
                        help="simulate looking up and swimming forward after arrival at a submerged object or door")
    parser.add_argument("--replay", type=Path, help="run the broadsword cases on a copy of the reported save")
    parser.add_argument("--fps-limit", type=int, default=60, help="frame rate cap in test profiles (default 60)")
    args = parser.parse_args()
    if args.fps_limit < 1:
        parser.error("--fps-limit must be positive")
    if args.replay:
        if not args.replay.is_file() or args.replay.suffix.lower() != ".omwsave":
            parser.error("--replay requires an existing .omwsave file")
        if any(case.route != "broken-broadsword" or case.start or case.swimmer
               for case in (CASES[name] for name in args.cases)):
            parser.error("select the broadsword cases at the saved position with --cases for --replay")
    args.output.mkdir(parents=True, exist_ok=True)
    job = Path(tempfile.mkdtemp(prefix="crossings-", dir=args.output.resolve()))
    print(f"Results in {job}", flush=True)
    results = []
    for name in args.cases:
        case = CASES[name]
        if args.replay:
            case = replace(case, walk=False, calm_npcs=False)
        route, config, settings = prepare(job, name, case, args.shape, bool(args.replay))
        if args.measure_return:
            if case.result != "pass" or route["kind"] not in ("object", "door"):
                parser.error("--measure-return requires an arrival case for a submerged object or door")
            route["measureReturn"] = True
        if args.replay and case.result == "pass":
            # An attack in the water can require a second decision before diving.
            route["crossings"].extend(["repeat", "confirm"])
        # Keep the fixture's travel budget separate from the scripted holds.
        route["timeout"] = route.get("timeout", 60) + decision_seconds(route["crossings"])
        directory = job / name
        result = run_route(args.engine.resolve(), directory, route, args.visible, config=config, settings=settings,
                           fps_limit=args.fps_limit, replay=args.replay)
        trace = trace_summary(directory)
        if args.replay and case.result == "pass" and (directory / "openmw.log").exists():
            log = (directory / "openmw.log").read_text(encoding="utf-8", errors="replace")
            if re.search(r"autowalk crossing offered In combat\..*risk has changed", log):
                case = replace(case, choices=("confirm", "confirm"))
        error = check(case, directory, result, trace)
        if args.measure_return and not error:
            ascent = trace.get("dive", {}).get("manual_return", {})
            if not trace["ended_swimming"] or ascent.get("seconds", 0) <= 0 or ascent.get("health", 0) <= 0:
                error = "did not swim up to air after the underwater arrival"
        results.append(dict(case=name, result=result, error=error, trace=trace, fps_limit=args.fps_limit))
        (job / "summary.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
        print(name, result, error or "OK", flush=True)
    return int(any(row["error"] for row in results))


if __name__ == "__main__":
    raise SystemExit(main())
