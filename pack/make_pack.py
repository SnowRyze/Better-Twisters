"""Builds skills/better-twisters.sp4: Twister, Whirlwind and Tornado as SkillEditor skill pack v4 entries.

The pack replaces the three skills in place (records 111, 112 and 311, no new skills). Their data is the game's own
(from the gsdata_en.dat given), with a new description: it says what the plugin does, and the plugin only changes a
shot whose skill has "Breaks debris" in its description, so the behaviour goes with these skills, not the old ones.

    py make_pack.py <game>\Assets\Data\gstorage\gsdata_en.dat

SP4 v4 (github.com/Torphedo/SkillEditor, src/mods.hxx): a 0x30-byte header ("SP4\0", pad to 0x20, u16 version 4,
u16 skill count, u16 animation profile count, pad), then 0x96-byte entries (the 0x90-byte record, u16 index,
u16 name offset, u16 description offset in the string pool), then the string pool. In the record, +0 is the text
row (the game's name key minus 1), as the game has it in memory and SkillEditor writes it.
"""
import os
import struct
import sys

SKILLS = [  # record index, name, description
    (111, "Twister", "[Move] Breaks debris, moves under roofs."),
    (112, "Whirlwind", "[Move] Breaks debris, moves under roofs."),
    (311, "Tornado", "[Move] Breaks debris, moves under roofs."),
]
MARKER = "Breaks debris"  # wind_breaks_debris.c looks for this


def main():
    gsdata = open(sys.argv[1], "rb").read()
    pool = b""
    entries = b""
    for idx, name, desc in SKILLS:
        assert MARKER in desc
        record = bytearray(gsdata[0x18 + idx * 0x90:0x18 + (idx + 1) * 0x90])
        key, skill_id = struct.unpack_from("<H4xH", record, 0)
        assert skill_id == idx, (idx, skill_id)
        # behaviour 10 (record +0x52 == 0, +0x7a == 10): the twister behaviour the plugin changes
        assert struct.unpack_from("<h", record, 0x52)[0] == 0 and struct.unpack_from("<h", record, 0x7a)[0] == 10, idx
        struct.pack_into("<H", record, 0, key - 1)
        name_off = len(pool)
        pool += name.encode("ascii") + b"\0"
        desc_off = len(pool)
        pool += desc.encode("ascii") + b"\0"
        entries += bytes(record) + struct.pack("<3H", idx, name_off, desc_off)
    header = b"SP4\0" + bytes(0x1C) + struct.pack("<3H", 4, len(SKILLS), 0) + bytes(10)
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "skills", "better-twisters.sp4")
    with open(out, "wb") as f:
        f.write(header + entries + pool)
    print(os.path.normpath(out), len(header + entries + pool), "bytes")


main()
