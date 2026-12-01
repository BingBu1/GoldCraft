#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Replay original B3 mode, target and spread fragments using private IDA captures.

Requires Unicorn and SHA-pinned original modules. No game process or production
DLL is executed. Output is a small TSV consumed by the actual C++ state test.
"""
import argparse
import hashlib
import json
import struct
from pathlib import Path

from unicorn import Uc, UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_32
from unicorn.x86_const import (UC_X86_REG_EAX, UC_X86_REG_EBP, UC_X86_REG_ECX,
                              UC_X86_REG_EDI, UC_X86_REG_ESI, UC_X86_REG_ESP)

SHA = {
    "mp": "39f962f34816411e615f01e5279d914204f7fd07c5a5112b0b303acafe0308b2",
    "client": "f4145136edbd229c219ea793bb3a6dcacea0b406ccc1e610138abbb8063bcbfd",
    "hw": "c7bddfda93c2e0877ea126a15a318b83cce74c59bb95e38a7301b08033ac7783",
}
STACK, FRAME, WEAPON, OWNER, TARGET, VTABLE, SERVICE = (
    0x5FF000, 0x5FF800, 0x600000, 0x610000, 0x620000, 0x630000, 0x640000)
STUB, ENT = 0x650000, 0x660000
RETURN = 0x500000


class Image:
    def __init__(self, path, name):
        self.data = path.read_bytes()
        assert hashlib.sha256(self.data).hexdigest() == SHA[name], name
        nt = struct.unpack_from("<I", self.data, 0x3C)[0]
        assert struct.unpack_from("<H", self.data, nt + 4)[0] == 0x14C
        opt = nt + 24
        self.base = struct.unpack_from("<I", self.data, opt + 28)[0]
        self.size = struct.unpack_from("<I", self.data, opt + 56)[0]
        section = opt + struct.unpack_from("<H", self.data, nt + 20)[0]
        self.sections = [struct.unpack_from("<4I", self.data, section + 40*i + 8)
                         for i in range(struct.unpack_from("<H", self.data, nt + 6)[0])]

    def raw(self, address, length):
        for virtual_size, rva, size, offset in self.sections:
            relative = address - self.base - rva
            if 0 <= relative and relative + length <= size:
                return self.data[offset + relative:offset + relative + length]
        raise ValueError(hex(address))


class Replay:
    def __init__(self, image):
        self.image = image
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_32)
        self.cpu.mem_map(image.base, (image.size + 4095) & ~4095)
        for _, rva, size, offset in image.sections:
            self.cpu.mem_write(image.base + rva, image.data[offset:offset+size])
        self.cpu.mem_map(0x500000, 0x200000)
        self.allowed, self.stops, self.adapters, self.seen = {}, set(), {}, set()
        self.output = None
        self.cpu.hook_add(UC_HOOK_CODE, self.step)

    def admit(self, lines, start, end):
        for i, row in enumerate(lines):
            address = int(row.get("addr", row.get("va")), 16)
            if start <= address < end:
                after = int(lines[i+1].get("addr", lines[i+1].get("va")), 16) if i+1 < len(lines) else end
                size = min(after, end) - address
                assert 0 < size <= 15, (hex(address), size)
                self.allowed[address] = size

    def put(self, address, value):
        self.cpu.mem_write(address, struct.pack("<I", value & 0xFFFFFFFF))

    def get(self, address):
        return struct.unpack("<I", self.cpu.mem_read(address, 4))[0]

    def ret(self, value, pop=0):
        stack = self.cpu.reg_read(UC_X86_REG_ESP)
        self.cpu.reg_write(UC_X86_REG_EAX, value)
        self.cpu.reg_write(UC_X86_REG_ESP, stack + 4 + pop)
        # UC_X86_REG_EIP imported here to keep callback behavior explicit.
        from unicorn.x86_const import UC_X86_REG_EIP
        self.cpu.reg_write(UC_X86_REG_EIP, self.get(stack))

    def step(self, cpu, address, size, _):
        if address in self.stops:
            self.output = address
            cpu.emu_stop()
            return
        if address in self.adapters:
            self.adapters[address]()
            return
        assert self.allowed.get(address) == size, (hex(address), size, "outside IDA range")
        assert bytes(cpu.mem_read(address, size)) == self.image.raw(address, size)
        self.seen.add(address)

    def run(self, address, stops):
        self.stops, self.output = set(stops), None
        self.cpu.reg_write(UC_X86_REG_ESP, STACK)
        self.cpu.reg_write(UC_X86_REG_EBP, FRAME)
        self.put(STACK, RETURN)
        self.cpu.emu_start(address, 0, count=1500)
        assert self.output is not None, "instruction budget exceeded"
        return self.output


def lines(section):
    return section["asm"]["lines"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--samples", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    captured = json.loads(args.evidence.read_text("utf8"))["evidence"]
    images = {name: Image(args.samples / (name + ".dll"), name) for name in SHA}
    replay = {name: Replay(image) for name, image in images.items()}
    mp, client, hw = (replay[name] for name in ("mp", "client", "hw"))
    mp.admit(captured["mpImpactTrace"]["result"][0]["matches"], 0x10FF7D27, 0x10FF7DBC)
    mp.admit(lines(captured["membership"]), 0x10618F50, 0x10618F78)
    mp.admit(lines(captured["modeList"]), 0x10623020, 0x10623090)
    mp.admit(captured["mpImpactTrace"]["result"][0]["matches"], 0x10FF7EB5, 0x10FF7EFB)
    mp.admit(lines(captured["mpPrimaryComplete"]), 0x10FF41D7, 0x10FF422E)
    client.admit(lines(captured["clientPrimary"]), 0x02617267, 0x026172BE)
    hw.admit(lines(captured["sharedSameTeam"]), 0x37AA3EC0, 0x37AA3EF8)

    # Explicit service/getter stand-ins: original membership and branches execute.
    current_mode, property_reads, target_player, target_class, same_rule = 0, [], 0, 0, 0
    mp.adapters[STUB] = lambda: mp.ret(SERVICE)
    mp.adapters[STUB+16] = lambda: mp.ret(current_mode)
    # Redirect original property getter calls to the bounded synthetic x87 adapter.
    def getter_adapter():
        from unicorn.x86_const import UC_X86_REG_EIP
        property_reads.append(mp.cpu.reg_read(UC_X86_REG_ECX))
        mp.cpu.reg_write(UC_X86_REG_EIP, STUB+48)
    mp.cpu.mem_write(STUB+48, b"\xD9\xEE\xC2\x04\x00")
    mp.adapters[0x105FEB30] = getter_adapter
    mp.adapters[STUB+48] = lambda: None
    mp.adapters[STUB+50] = lambda: mp.ret(0, 4)
    mp.put(0x12278834, STUB)
    mp.put(SERVICE, VTABLE)
    mp.put(VTABLE+0x190, STUB+16)
    mp.put(WEAPON+0x204, 0x680000)

    output, modes, targets, spreads, same_teams = [], [], [], [], []
    for current_mode in range(256):
        property_reads.clear()
        mp.cpu.reg_write(UC_X86_REG_ESI, WEAPON)
        mp.run(0x10FF7D27, [0x10FF7DBC])
        offsets = [x - 0x680000 for x in property_reads]
        assert len(offsets) == 2 and offsets in ([0x70,0x118],[0xA8,0x150],[0xE0,0x188]), offsets
        selected = {[0x70,0x118][0]:2, 0xA8:1, 0xE0:0}[offsets[0]]
        modes.append([current_mode, selected])
        output.append(f"M {current_mode} {selected}")

    mp.adapters[STUB+64] = lambda: mp.ret(same_rule)
    mp.adapters[STUB+80] = lambda: mp.ret(target_player)
    mp.adapters[STUB+96] = lambda: mp.ret(target_class)
    mp.put(VTABLE+0xC4, STUB+64)
    mp.put(TARGET, 0x670000)
    mp.put(0x670000+0xBC, STUB+80)
    mp.put(0x670000+0x30, STUB+96)
    mp.put(WEAPON+0xD0, OWNER)
    for same in (0, 1):
        for same_rule in (0, 1, 2, 255):
            for target_player in (0, 1, 2):
                for target_class in (0, 2, 17, 18):
                    mp.put(OWNER+0x6C, 2)
                    mp.put(TARGET+0x6C, 2 if same else 1)
                    mp.cpu.reg_write(UC_X86_REG_ESI, WEAPON)
                    mp.cpu.reg_write(UC_X86_REG_EDI, TARGET)
                    accepted = mp.run(0x10FF7EB5, [0x10FF7EFB,0x10FF7FE0]) == 0x10FF7EFB
                    row = [same, same_rule, target_player, target_class, int(accepted)]
                    targets.append(row)
                    output.append("T " + " ".join(map(str,row)))

    # SharedData vC4 uses the original HW mode membership helper.
    # Substitute only the getter and membership callback with exact captured
    # membership results for its three-mode list; test the byte gate in HW.
    hw.put(0x39414560, VTABLE)
    hw.put(VTABLE+0x190, STUB)
    hw.adapters[STUB] = lambda: hw.ret(current_mode)
    def member_hw():
        stack = hw.cpu.reg_read(UC_X86_REG_ESP)
        value = hw.get(stack+4)
        choices = [hw.get(stack+8+4*i) for i in range(3)]
        assert choices == [6,7,42]
        hw.ret(int(value in choices))
    hw.adapters[0x37472720] = member_hw
    for current_mode in range(256):
        for override in (0, 1, 2, 255):
            hw.cpu.reg_write(UC_X86_REG_ECX, SERVICE)
            hw.cpu.mem_write(SERVICE+0x38F, bytes([override]))
            hw.run(0x37AA3EC0, [RETURN])
            result = hw.cpu.reg_read(UC_X86_REG_EAX) & 255
            same_teams.append([current_mode,override,result])
            output.append(f"F {current_mode} {override} {result}")

    for name, instance, begin, end, deadline_offset, byte_offset, globals_ptr in (
        ("mp",mp,0x10FF41D7,0x10FF422E,0x2EB0,0x192D,0x122788F4),
        ("client",client,0x02617267,0x026172BE,0x244C,0xED1,0x038FEDFC)):
        for bcs in (0,1):
            for deadline in (-1.,9.,10.,11.):
                for byte in (0,1,255):
                    for flags in (0,0x200,0x4000,0x4200):
                        instance.put(globals_ptr, SERVICE)
                        instance.cpu.mem_write(SERVICE, struct.pack("<f",10.))
                        instance.cpu.mem_write(OWNER+deadline_offset, struct.pack("<f",deadline))
                        instance.cpu.mem_write(OWNER+byte_offset, bytes([byte]))
                        instance.put(OWNER+8,ENT);instance.put(ENT+0x1C8,flags)
                        instance.cpu.mem_write(WEAPON+0x198,struct.pack("<f",.5))
                        instance.cpu.mem_write(FRAME-4,struct.pack("<f",.23 if bcs else .2))
                        instance.cpu.mem_write(FRAME-8,struct.pack("<f",.05 if bcs else .04))
                        instance.cpu.reg_write(UC_X86_REG_EBP,FRAME)
                        instance.cpu.reg_write(UC_X86_REG_ESI,WEAPON)
                        instance.cpu.reg_write(UC_X86_REG_ECX,OWNER)
                        instance.cpu.reg_write(UC_X86_REG_EAX,SERVICE)
                        instance.run(begin,[end])
                        from unicorn.x86_const import UC_X86_REG_XMM1
                        bits=instance.cpu.reg_read(UC_X86_REG_XMM1)&0xFFFFFFFF
                        row=[bcs,int(deadline>10.),byte,int(bool(flags&0x200)),0x3F000000,bits]
                        spreads.append([name,*row])
                        output.append("S "+" ".join(map(str,row)))

    args.output.parent.mkdir(parents=True,exist_ok=True)
    args.output.write_text("\n".join(output)+"\n",encoding="ascii")
    receipt={"samples":SHA,"evidenceSHA256":hashlib.sha256(args.evidence.read_bytes()).hexdigest(),
             "cases":{"mode":len(modes),"target":len(targets),"sameTeam":len(same_teams),"spread":len(spreads)},
             "uniqueOriginalInstructions":{name:len(r.seen) for name,r in replay.items()},
             "adapters":["shared service and mode getter","property getter x87 zero return",
                         "target virtual results","HW list membership (asserted original list)"],
             "fixtureSHA256":hashlib.sha256(args.output.read_bytes()).hexdigest(),
             "gameDLL":False,"deployed":False,"liveGameplay":False}
    args.output.with_suffix(".json").write_text(json.dumps(receipt,indent=2)+"\n","utf8")
    print(json.dumps(receipt))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
