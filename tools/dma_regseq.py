#!/usr/bin/env python3
"""Day 9b: compare the DMA engine's registers in Verilog with the Python model.

This script generates a seeded random sequence of register writes and reads
for the DMA engine. The value every read must return is predicted by
DmaRegModel (below), which is built on the register model of Day 7.
tb/tb_dma_regs.cpp replays the same sequence on the Verilog engine and
compares every read with the prediction.

    python3 tools/dma_regseq.py --seed 1 --count 3000 -o build/dma_regseq.txt

Sequence file format, one operation per line:
    W <offset> <value>      write <value> to the register at <offset>
    R <offset> <expected>   read the register at <offset>; it must equal <expected>
All numbers are hexadecimal. Lines starting with '#' are comments.
"""
import argparse
import random
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from regmodel import ModelBus, load_spec  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
SPEC = ROOT / "tools" / "regs.toml"
WINDOW = 0x20            # the engine decodes 5 address bits: offsets 0x00..0x1C


class DmaRegModel:
    """Register-level model of the DMA engine, as the replay testbench sees it.

    ModelBus only knows the access rules of the specification (rw, ro, wo,
    w1c). The engine also *acts* when some registers are written. Those
    behaviours, written in the description fields of regs.toml, are added here:

    * Writing CTRL with START = 1 clears DONE and then
        - if LEN is 0: sets DONE at once, with no bus traffic;
        - otherwise:   starts a copy. The replay testbench answers every bus
                       access with an error, so the engine sets ERROR and stops.
    * STATUS.IRQ always equals CTRL.IRQ_EN AND STATUS.DONE.

    The engine is never busy between two operations, because the testbench
    waits until it is idle after every write. So BUSY is always 0 here and
    "start while busy" is not modelled (the Day 5 testbench covers it).
    """

    def __init__(self, regmap):
        self.bus = ModelBus(regmap)
        self.periph = regmap.peripheral("DMA")
        self.regs = {r.name: r for r in self.periph.registers}
        self.by_offset = {r.offset: r for r in self.periph.registers}
        self.events = {"start_len0": 0, "start_error": 0, "irq_high": 0}

    def _stored(self, name):
        return self.bus.stored[self.regs[name].address]

    def _field(self, name, field):
        return self.regs[name].field(field).extract(self._stored(name))

    def write(self, offset, value):
        reg = self.by_offset.get(offset)
        if reg is None:
            return                                     # unused offset: ignored
        self.bus.write32(reg.address, value)
        if reg.name == "CTRL" and reg.field("START").extract(value):
            if self._stored("LEN") == 0:
                self.bus.hardware_set("DMA_STATUS", DONE=1)
                self.events["start_len0"] += 1
            else:
                self.bus.hardware_set("DMA_STATUS", DONE=0, ERROR=1)
                self.events["start_error"] += 1
        irq = self._field("CTRL", "IRQ_EN") & self._field("STATUS", "DONE")
        self.bus.hardware_set("DMA_STATUS", IRQ=irq)
        self.events["irq_high"] += irq

    def read(self, offset):
        reg = self.by_offset.get(offset)
        if reg is None:
            return 0                                   # unused offset reads 0
        return self.bus.read32(reg.address)


def random_value(rng, reg_name):
    """Values that exercise every bit, with extra weight on interesting ones."""
    choice = rng.random()
    if reg_name == "LEN" and choice < 0.5:
        return 0                                       # makes zero-length starts common
    if reg_name == "CTRL":
        value = rng.getrandbits(32) & ~1               # START is added below, sometimes
        return value | (1 if rng.random() < 0.3 else 0)
    if choice < 0.15:
        return 0
    if choice < 0.30:
        return 0xFFFFFFFF
    if choice < 0.45:
        return 1 << rng.randrange(32)                  # one bit set
    return rng.getrandbits(32)


def generate(seed, count, regmap):
    rng = random.Random(seed)
    model = DmaRegModel(regmap)
    names = sorted(model.regs)
    unused = [o for o in range(0, WINDOW, 4) if o not in model.by_offset]
    lines = ["# DMA register sequence, seed %d, %d operations" % (seed, count)]
    for _ in range(count):
        if rng.random() < 0.08 and unused:
            offset, name = rng.choice(unused), None
        else:
            name = rng.choice(names)
            offset = model.regs[name].offset
        if rng.random() < 0.5:
            lines.append("R %02x %08x" % (offset, model.read(offset)))
        else:
            value = random_value(rng, name)
            model.write(offset, value)
            lines.append("W %02x %08x" % (offset, value))
    # Finish by reading every register once, so the final state is compared too.
    for offset in range(0, WINDOW, 4):
        lines.append("R %02x %08x" % (offset, model.read(offset)))
    return lines, model.events


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--count", type=int, default=3000)
    ap.add_argument("-o", "--output", default=str(ROOT / "build" / "dma_regseq.txt"))
    args = ap.parse_args(argv)

    lines, events = generate(args.seed, args.count, load_spec(SPEC))
    out = Path(args.output)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text("\n".join(lines) + "\n")
    reads = sum(1 for line in lines if line.startswith("R "))
    print("wrote %s: %d operations (%d reads), seed %d" % (out, len(lines) - 1, reads, args.seed))
    print("events: %d zero-length starts, %d starts ending in a bus error, "
          "%d writes leaving IRQ high" % (events["start_len0"], events["start_error"],
                                          events["irq_high"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
