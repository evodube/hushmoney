#!/usr/bin/env python3
# Hush Money - pay off the witness before they tell the guards, in Skyrim Special Edition.
# Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).

"""Generates HushMoney.esp (ESL-flagged, master Skyrim.esm only, no scripts: HushMoney.dll does the work), its SEQ file
and src/EspIds.h.

Records:
  QUST  HM_Quest           start-game-enabled, holds the dialogue (priority 90: its topics at the top of the list)
  GLOB  HM_Price           the hush price of the witness you're looking at / talking to (the DLL sets it)
  FACT  HM_WitnessFaction  the DLL puts each witness in it while they're waiting to be paid (hidden)
  EFSH  HM_WitnessGlowFXS  the glow on a witness: the game's Detect Life shader (LifeDetected) in Turn Undead gold
  DIAL/INFO/DLBR
        HM_Pay     "Here's 50 gold. You didn't see anything."   (the DLL writes the price into the topic)
        HM_Broke   "I don't have 50 gold."                       (shown instead of Pay when you're short)
        HM_Refuse  "I'm not paying you anything."                (they go straight to the guards)
        HM_Bounty  "I'd like to pay my bounty. (92 gold)"        (any hold guard: pay and walk free, see Fines.cpp)
Every NPC line has a silent voice file for each of the game's people voice types (tools/make_voices.py), so its
subtitle stays up long enough to read.

Usage: python3 tools/make_esp.py <Skyrim Data folder with Skyrim.esm>
"""
import os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from esmread import ESM, subs

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PLUGIN = "HushMoney.esp"
QUEST_EDID = "HM_Quest"   # (<= 10 characters and topics <= 9: nothing is cut from the voice file names)
M = 0x01000000            # one master (Skyrim.esm): our records are 01xxxxxx in the file

# ---- Skyrim.esm
PLAYER_REF = 0x00000014
GOLD = 0x0000000F                 # Gold001
GUARD_FACTION = 0x00086EEE        # IsGuardFaction (every hold guard)
LIFE_DETECTED = 0x00000146        # EFSH LifeDetected (Detect Life's glow)
GOLD_GRADIENT = "Effects\\Gradients\\GradTurnMagic.dds"   # Turn Undead's golden palette

# ---- our FormIDs (stable: voice files are named after the INFO ids, so never renumber; add new ones at the end)
IDS = {"Quest": 0x800, "Price": 0x801, "Faction": 0x802, "Glow": 0x803, "GuardBounty": 0x804}
TOPICS = [  # key, editor ID, kind, player's line (the DLL rewrites Pay's and Broke's with the price)
    ("pay", "HM_Pay", "top", "Here's the gold. You didn't see anything."),
    ("broke", "HM_Broke", "top", "I don't have that much on me."),
    ("refuse", "HM_Refuse", "top", "I'm not paying you anything."),
    ("bounty", "HM_Bounty", "top", "I'd like to pay my bounty."),   # any hold guard, when you have one with their hold
]
TOPIC_ID = {"pay": 0x811, "broke": 0x812, "refuse": 0x813, "bounty": 0x814}  # (0x810: HM_Hello, dropped)
BRANCH_ID = {"pay": 0x821, "broke": 0x822, "refuse": 0x823, "bounty": 0x824}

# INFOs: key, topic, flags, the NPC's line, emotion (type, value), seconds of silence for its voice file
#   emotion: 0 Neutral 1 Anger 2 Disgust 3 Fear 4 Sad 5 Happy 6 Surprise
RANDOM, RANDOM_END, GOODBYE = 0x0002, 0x0020, 0x0001
INFOS = [
    ("Pay1", "pay", RANDOM | GOODBYE, "See what? I didn't see a thing.", (5, 30), 2.4),
    ("Pay2", "pay", RANDOM | RANDOM_END | GOODBYE, "Pleasure doing business. Our secret.", (5, 40), 2.6),
    ("Broke1", "broke", GOODBYE, "Then the guards will be glad to hear about it.", (1, 40), 3.0),
    ("Refuse1", "refuse", GOODBYE, "Suit yourself. I'm telling the guards.", (1, 50), 2.6),
    ("Bounty1", "bounty", GOODBYE, "Your debt's paid. Now stay out of trouble.", (0, 50), 2.6),
]
INFO_ID = {"Pay1": 0x833, "Pay2": 0x834, "Broke1": 0x835, "Refuse1": 0x836, "Bounty1": 0x837}   # (0x830-0x832: the greetings, dropped)


def fid(local): return M | local


# ================================================================== record writing

def sub(tag, data): return tag.encode() + struct.pack("<H", len(data)) + data
def zstr(s): return s.encode("cp1252") + b"\0"
def u8(v): return struct.pack("<B", v)
def u16(v): return struct.pack("<H", v)
def u32(v): return struct.pack("<I", v)
def i32(v): return struct.pack("<i", v)
def f32(v): return struct.pack("<f", v)

COUNT = 0


def record(tag, formid, payload, flags=0):
    global COUNT
    COUNT += 1
    return tag.encode() + struct.pack("<IIIHHHH", len(payload), flags & ~0x40000, formid, 0, 0, 44, 0) + payload


def group(label, payload, gtype=0):
    global COUNT
    COUNT += 1
    lab = label.encode() if isinstance(label, str) else label
    return b"GRUP" + struct.pack("<I4siHHI", 24 + len(payload), lab, gtype, 0, 0, 0) + payload


# ---- conditions: func(p1) <op> value. op: 0 ==, 1 !=, 2 >, 3 >=, 4 <, 5 <=
GET_ITEM_COUNT, GET_IN_FACTION = 47, 71
RUN_ON_SUBJECT, RUN_ON_REFERENCE = 0, 2
EQ, NE, GT, GE, LT, LE = 0, 1, 2, 3, 4, 5


def ctda(func, op, value, p1=0, run_on=RUN_ON_SUBJECT, ref=0, use_global=False):
    flags = 4 if use_global else 0
    v = u32(value) if use_global else f32(float(value))   # use_global: value is a GLOB's FormID
    return sub("CTDA", u8((op << 5) | flags) + b"\0\0\0" + v + u16(func) + u16(0) +
               u32(p1) + u32(0) + u32(run_on) + u32(ref) + i32(-1))


def witness():   # the speaker is a witness waiting to be paid
    return ctda(GET_IN_FACTION, EQ, 1, fid(IDS["Faction"]))


def gold(op):    # the player's gold <op> the price
    return ctda(GET_ITEM_COUNT, op, fid(IDS["Price"]), GOLD, run_on=RUN_ON_REFERENCE, ref=PLAYER_REF, use_global=True)


def guard():     # the speaker is a hold guard
    return ctda(GET_IN_FACTION, EQ, 1, GUARD_FACTION)


def bounty_gold():  # the player can pay their bounty with the guard's hold (the DLL keeps HM_GuardBounty sky-high without one)
    return ctda(GET_ITEM_COUNT, GE, fid(IDS["GuardBounty"]), GOLD, run_on=RUN_ON_REFERENCE, ref=PLAYER_REF, use_global=True)


CONDITIONS = {"pay": witness() + gold(GE), "broke": witness() + gold(LT), "refuse": witness(), "bounty": guard() + bounty_gold()}


# ================================================================== the records

def info(key, flags, line, emo, prev):
    p = sub("EDID", zstr("HM_" + key)) + sub("ENAM", u16(flags) + u16(0)) + sub("PNAM", u32(prev)) + sub("CNAM", u8(0))
    trdt = u32(emo[0]) + u32(emo[1]) + u32(0) + u8(1) + b"\0\0\0" + u32(0) + u8(1) + b"\0\0\0"
    p += sub("TRDT", trdt) + sub("NAM1", zstr(line)) + sub("NAM2", zstr("HM_" + key)) + sub("NAM3", zstr(""))
    topic = next(t for k, t, *_ in INFOS if k == key)
    p += CONDITIONS[topic]
    return record("INFO", fid(INFO_ID[key]), p)


def dialogue():
    out = b""
    prio = 90.0
    for k, edid, kind, prompt in TOPICS:
        mine, prev = [], 0
        for key, topic, flags, line, emo, secs in INFOS:
            if topic == k:
                mine.append(info(key, flags, line, emo, prev))
                prev = fid(INFO_ID[key])
        p = sub("EDID", zstr(edid))
        if prompt:
            p += sub("FULL", zstr(prompt))
        p += sub("PNAM", f32(prio))
        if kind == "top":
            p += sub("BNAM", u32(fid(BRANCH_ID[k])))
        p += sub("QNAM", u32(fid(IDS["Quest"])))
        p += sub("DATA", u8(0) + u8(0) + u16(0)) + sub("SNAM", b"CUST")    # Topic / Custom
        p += sub("TIFC", u32(len(mine)))
        out += record("DIAL", fid(TOPIC_ID[k]), p) + group(u32(fid(TOPIC_ID[k])), b"".join(mine), 7)
        if kind == "top":
            prio -= 0.1   # (the menu lists higher priority first: Pay, Broke, Refuse)
    return out


def branches():
    out = b""
    for k, edid, kind, prompt in TOPICS:
        if kind == "top":
            p = (sub("EDID", zstr(edid + "B")) + sub("QNAM", u32(fid(IDS["Quest"]))) + sub("TNAM", u32(0)) +
                 sub("DNAM", u32(0x1)) + sub("SNAM", u32(fid(TOPIC_ID[k]))))   # 0x1: top-level
            out += record("DLBR", fid(BRANCH_ID[k]), p)
    return out


def quest():
    # Start Game Enabled 0x1, Allow Repeated Stages 0x8, 0x10 (as the game's own dialogue quests); priority 90; Misc
    p = (sub("EDID", zstr(QUEST_EDID)) + sub("FULL", zstr("Hush Money")) +
         sub("DNAM", u16(0x0019) + u8(90) + u8(0) + u32(0) + u32(6)) + sub("NEXT", b"") + sub("ANAM", u32(0)))
    return record("QUST", fid(IDS["Quest"]), p)


def faction():
    # hidden from the player (0x1), tracks no crime, no relations: only a flag the dialogue checks
    p = sub("EDID", zstr("HM_WitnessFaction")) + sub("DATA", u32(0x1)) + sub("CRVA", b"\0" * 20)
    return record("FACT", fid(IDS["Faction"]), p)


def price_global():
    return record("GLOB", fid(IDS["Price"]), sub("EDID", zstr("HM_Price")) + sub("FNAM", b"s") + sub("FLTV", f32(0)))


def guard_bounty_global():   # the bounty the guard you're facing would take (1e9 when there's none: no topic)
    return record("GLOB", fid(IDS["GuardBounty"]), sub("EDID", zstr("HM_GuardBounty")) + sub("FNAM", b"f") + sub("FLTV", f32(1e9)))


def glow(vanilla):
    """The game's LifeDetected (Detect Life) shader, with Turn Undead's gold palette."""
    t, fl, d = vanilla
    out = b""
    for tag, v in subs(d):
        if tag == "EDID":
            out += sub("EDID", zstr("HM_WitnessGlowFXS"))
        elif tag == "NAM9":
            out += sub("NAM9", zstr(GOLD_GRADIENT))
        else:
            out += sub(tag, v)
    return record("EFSH", fid(IDS["Glow"]), out, fl)


def load_vanilla(data):
    esm = ESM(os.path.join(data, "Skyrim.esm"))
    for k, t, off, size, fl, f, p in esm.walk():
        if k == "R" and f == LIFE_DETECTED:
            return (t, fl, esm.payload(off))
    sys.exit("LifeDetected (EFSH 00000146) not found in Skyrim.esm")


def build(life_detected):
    global COUNT
    COUNT = 0
    body = (group("GLOB", price_global() + guard_bounty_global()) + group("FACT", faction()) + group("EFSH", glow(life_detected)) +
            group("DIAL", dialogue()) + group("QUST", quest()) + group("DLBR", branches()))
    top_id = max([*IDS.values(), *TOPIC_ID.values(), *BRANCH_ID.values(), *INFO_ID.values()])
    hedr = struct.pack("<fiI", 1.70, COUNT, top_id + 1)
    tes4 = (sub("HEDR", hedr) + sub("CNAM", zstr("evodube")) +
            sub("SNAM", zstr("Hush Money: pay off the witness before they tell the guards")) +
            sub("MAST", zstr("Skyrim.esm")) + sub("DATA", b"\0" * 8))
    return record("TES4", 0, tes4, flags=0x200) + body   # 0x200 = ESL (light plugin)


def voice_lines():
    """(voice file name without folder, seconds) for every NPC line: <quest>_<topic>_<INFO id>_1.wav"""
    edid = {k: e for k, e, *_ in TOPICS}
    return [(f"{QUEST_EDID}_{edid[topic]}_{INFO_ID[key]:08X}_1.wav", secs) for key, topic, _, _, _, secs in INFOS]


def write_ids():
    lines = [
        "// Hush Money - pay off the witness before they tell the guards, in Skyrim Special Edition.",
        "// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).",
        "#pragma once",
        "// Generated by tools/make_esp.py - keep in sync with HushMoney.esp.",
        "",
        "namespace EspIds",
        "{",
        f'\tinline constexpr const char* kPlugin = "{PLUGIN}";',
        f"\tinline constexpr RE::FormID kQuest = 0x{IDS['Quest']:X};",
        f"\tinline constexpr RE::FormID kPrice = 0x{IDS['Price']:X};",
        f"\tinline constexpr RE::FormID kWitnessFaction = 0x{IDS['Faction']:X};",
        f"\tinline constexpr RE::FormID kGlow = 0x{IDS['Glow']:X};",
        f"\tinline constexpr RE::FormID kGuardBounty = 0x{IDS['GuardBounty']:X};",
    ]
    for k, edid, *_ in TOPICS:
        lines.append(f"\tinline constexpr RE::FormID kTopic{k.capitalize()} = 0x{TOPIC_ID[k]:X};")
    for k, *_ in INFOS:
        lines.append(f"\tinline constexpr RE::FormID kInfo{k} = 0x{INFO_ID[k]:X};")
    lines += ["", "\t// Skyrim.esm", f"\tinline constexpr RE::FormID kGold = 0x{GOLD:06X};  // Gold001", f"\tinline constexpr RE::FormID kGuardFaction = 0x{GUARD_FACTION:06X};  // IsGuardFaction", "}", ""]
    open(os.path.join(ROOT, "src", "EspIds.h"), "w", newline="\n").write("\n".join(lines))


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    esp = build(load_vanilla(sys.argv[1]))
    open(os.path.join(ROOT, PLUGIN), "wb").write(esp)
    # start-game-enabled quests with dialogue need a SEQ file
    os.makedirs(os.path.join(ROOT, "SEQ"), exist_ok=True)
    open(os.path.join(ROOT, "SEQ", PLUGIN[:-4] + ".seq"), "wb").write(u32(fid(IDS["Quest"])))
    # the voice lines tools/make_voices.py writes silent files for
    with open(os.path.join(ROOT, "tools", "voice_lines.txt"), "w", newline="\n") as f:
        for name, secs in voice_lines():
            f.write(f"{name} {secs}\n")
    write_ids()
    print(f"wrote {PLUGIN} ({len(esp)} bytes, {COUNT} records and groups), its SEQ file, src/EspIds.h and "
          f"tools/voice_lines.txt")


if __name__ == "__main__":
    main()
