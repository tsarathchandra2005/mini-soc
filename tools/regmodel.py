"""Register model for the mini system-on-chip.

Loads and validates the register specification (tools/regs.toml) and provides
a small register-access library: decode and encode register values, a software
model of the access rules (read-only, write-only, write-one-to-clear) and a
bus abstraction so that the same code can talk to a real device, a debugger
or a simulation.
"""
import re
import tomllib
from dataclasses import dataclass

ACCESS_TYPES = ("rw", "ro", "wo", "w1c")
NAME_RE = re.compile(r"^[A-Z][A-Z0-9_]*$")
WORD_MASK = 0xFFFFFFFF


class SpecError(Exception):
    """The specification file is invalid."""


@dataclass(frozen=True)
class Field:
    name: str
    msb: int
    lsb: int
    access: str
    reset: int
    description: str

    @property
    def width(self):
        return self.msb - self.lsb + 1

    @property
    def mask(self):
        return ((1 << self.width) - 1) << self.lsb

    def extract(self, value):
        """Return this field's value out of a whole-register value."""
        return (value & self.mask) >> self.lsb

    def insert(self, value, field_value):
        """Return `value` with this field replaced by `field_value`."""
        if field_value < 0 or field_value >= (1 << self.width):
            raise ValueError("value 0x%x does not fit in field %s (%d bits)"
                             % (field_value, self.name, self.width))
        return ((value & ~self.mask) & WORD_MASK) | (field_value << self.lsb)


@dataclass(frozen=True)
class Register:
    peripheral: str
    name: str
    offset: int
    address: int
    description: str
    fields: tuple
    rtl_name: object   # name used in the Verilog source, or None

    @property
    def full_name(self):
        return "%s_%s" % (self.peripheral, self.name)

    @property
    def reset(self):
        value = 0
        for f in self.fields:
            value |= f.reset << f.lsb
        return value

    def field(self, name):
        for f in self.fields:
            if f.name == name:
                return f
        raise KeyError("register %s has no field %s" % (self.full_name, name))

    def decode(self, value):
        """Split a register value into {field name: field value}."""
        return {f.name: f.extract(value) for f in self.fields}

    def encode(self, **values):
        """Build a register value from field values. Unnamed fields keep reset."""
        word = self.reset
        for name, field_value in values.items():
            word = self.field(name).insert(word, field_value)
        return word

    def read_value(self, stored):
        """What a read returns when the register holds `stored`: write-only
        fields read as zero."""
        out = stored
        for f in self.fields:
            if f.access == "wo":
                out &= ~f.mask
        return out & WORD_MASK

    def apply_write(self, stored, written):
        """New stored value after software writes `written` to the register.
        rw and wo fields take the written value, ro fields are unchanged,
        w1c fields are cleared where a 1 is written."""
        new = stored
        for f in self.fields:
            if f.access in ("rw", "wo"):
                new = (new & ~f.mask) | (written & f.mask)
            elif f.access == "w1c":
                new &= ~(written & f.mask)
        return new & WORD_MASK

    def describe(self, value):
        parts = ["%s=0x%x" % (f.name, f.extract(value)) for f in self.fields]
        return "%s = 0x%08x (%s)" % (self.full_name, value, ", ".join(parts))


@dataclass(frozen=True)
class Peripheral:
    name: str
    description: str
    base: int
    size: int
    rtl_select: str
    registers: tuple


@dataclass(frozen=True)
class Memory:
    name: str
    base: int
    size: int
    description: str


class RegisterMap:
    def __init__(self, soc_name, peripherals, memories):
        self.soc_name = soc_name
        self.peripherals = tuple(peripherals)
        self.memories = tuple(memories)

    def all_registers(self):
        for p in self.peripherals:
            for r in p.registers:
                yield r

    def peripheral(self, name):
        for p in self.peripherals:
            if p.name == name:
                return p
        raise KeyError(name)

    def register(self, full_name):
        for r in self.all_registers():
            if r.full_name == full_name:
                return r
        raise KeyError(full_name)

    def lookup(self, address):
        """Return the register at `address`, or None."""
        for r in self.all_registers():
            if r.address == address:
                return r
        return None


# ------------------------------------------------------------------ loading
def _need(table, key, kind, where):
    if key not in table:
        raise SpecError("%s: missing '%s'" % (where, key))
    value = table[key]
    if kind is int and isinstance(value, bool):
        raise SpecError("%s: '%s' must be an integer" % (where, key))
    if not isinstance(value, kind):
        raise SpecError("%s: '%s' must be %s" % (where, key, kind.__name__))
    return value


def _name(table, where):
    name = _need(table, "name", str, where)
    if not NAME_RE.match(name):
        raise SpecError("%s: name '%s' must be upper case letters, digits and "
                        "underscores, starting with a letter" % (where, name))
    return name


def _parse_field(raw, where):
    name = _name(raw, where)
    where = "%s.%s" % (where, name)
    msb = _need(raw, "msb", int, where)
    lsb = _need(raw, "lsb", int, where)
    access = _need(raw, "access", str, where)
    if not (0 <= lsb <= msb <= 31):
        raise SpecError("%s: bits must satisfy 0 <= lsb <= msb <= 31 (got msb=%d, lsb=%d)"
                        % (where, msb, lsb))
    if access not in ACCESS_TYPES:
        raise SpecError("%s: access '%s' must be one of %s"
                        % (where, access, ", ".join(ACCESS_TYPES)))
    reset = raw.get("reset", 0)
    if not isinstance(reset, int) or isinstance(reset, bool):
        raise SpecError("%s: reset must be an integer" % where)
    if reset < 0 or reset >= (1 << (msb - lsb + 1)):
        raise SpecError("%s: reset value 0x%x does not fit in the field" % (where, reset))
    return Field(name, msb, lsb, access, reset, raw.get("description", ""))


def _parse_register(raw, periph, where):
    name = _name(raw, where)
    where = "%s.%s" % (where, name)
    offset = _need(raw, "offset", int, where)
    if offset < 0 or offset % 4:
        raise SpecError("%s: offset 0x%x must be a non-negative multiple of 4" % (where, offset))
    if offset + 4 > periph["size"]:
        raise SpecError("%s: offset 0x%x lies outside the peripheral window (size 0x%x)"
                        % (where, offset, periph["size"]))
    raw_fields = raw.get("field", [])
    if not raw_fields:
        raise SpecError("%s: a register needs at least one field" % where)
    fields = []
    used = 0
    seen = set()
    for rf in raw_fields:
        f = _parse_field(rf, where)
        if f.name in seen:
            raise SpecError("%s: duplicate field name %s" % (where, f.name))
        seen.add(f.name)
        if used & f.mask:
            raise SpecError("%s: field %s overlaps another field" % (where, f.name))
        used |= f.mask
        fields.append(f)
    fields.sort(key=lambda f: f.lsb)
    return Register(periph["name"], name, offset, periph["base"] + offset,
                    raw.get("description", ""), tuple(fields),
                    raw.get("rtl_name"))


def _check_overlap(regions):
    """regions: list of (label, base, size)."""
    ordered = sorted(regions, key=lambda r: r[1])
    for a, b in zip(ordered, ordered[1:]):
        if a[1] + a[2] > b[1]:
            raise SpecError("address windows of %s and %s overlap" % (a[0], b[0]))


def parse_spec(data):
    """Validate a parsed TOML document and return a RegisterMap."""
    soc = data.get("soc", {})
    soc_name = soc.get("name", "soc")
    regions = []
    names = set()

    memories = []
    for raw in data.get("memory", []):
        name = _name(raw, "memory")
        where = "memory.%s" % name
        base = _need(raw, "base", int, where)
        size = _need(raw, "size", int, where)
        if size <= 0 or base % 4 or size % 4:
            raise SpecError("%s: base and size must be positive multiples of 4" % where)
        if name in names:
            raise SpecError("duplicate name %s" % name)
        names.add(name)
        memories.append(Memory(name, base, size, raw.get("description", "")))
        regions.append((name, base, size))

    peripherals = []
    for raw in data.get("peripheral", []):
        name = _name(raw, "peripheral")
        where = "peripheral.%s" % name
        base = _need(raw, "base", int, where)
        size = _need(raw, "size", int, where)
        if base % 4 or size <= 0 or size % 4:
            raise SpecError("%s: base must be a multiple of 4 and size a positive multiple of 4" % where)
        if name in names:
            raise SpecError("duplicate name %s" % name)
        names.add(name)
        regions.append((name, base, size))
        periph = {"name": name, "base": base, "size": size}
        regs = []
        reg_names = set()
        offsets = set()
        for rr in raw.get("register", []):
            r = _parse_register(rr, periph, where)
            if r.name in reg_names:
                raise SpecError("%s: duplicate register name %s" % (where, r.name))
            if r.offset in offsets:
                raise SpecError("%s: two registers at offset 0x%x" % (where, r.offset))
            reg_names.add(r.name)
            offsets.add(r.offset)
            regs.append(r)
        if not regs:
            raise SpecError("%s: a peripheral needs at least one register" % where)
        regs.sort(key=lambda r: r.offset)
        peripherals.append(Peripheral(name, raw.get("description", ""), base, size,
                                      raw.get("rtl_select", name.lower()), tuple(regs)))
    if not peripherals:
        raise SpecError("the specification contains no peripherals")
    _check_overlap(regions)
    return RegisterMap(soc_name, peripherals, memories)


def load_spec(path):
    with open(path, "rb") as fh:
        try:
            data = tomllib.load(fh)
        except tomllib.TOMLDecodeError as exc:
            raise SpecError("%s: %s" % (path, exc))
    return parse_spec(data)


# ------------------------------------------------------------------ access
class Bus:
    """Anything that can read and write 32-bit words at an address."""

    def read32(self, address):
        raise NotImplementedError

    def write32(self, address, value):
        raise NotImplementedError


class ModelBus(Bus):
    """Software model of the peripherals: applies the access rules of the
    specification. Useful as a reference model in tests."""

    def __init__(self, regmap):
        self.regmap = regmap
        self.stored = {r.address: r.reset for r in regmap.all_registers()}

    def _reg(self, address):
        reg = self.regmap.lookup(address)
        if reg is None:
            raise KeyError("no register at address 0x%08x" % address)
        return reg

    def read32(self, address):
        reg = self._reg(address)
        return reg.read_value(self.stored[address])

    def write32(self, address, value):
        reg = self._reg(address)
        self.stored[address] = reg.apply_write(self.stored[address], value & WORD_MASK)

    def hardware_set(self, full_name, **fields):
        """Pretend the hardware changed some fields itself (for example BUSY or DONE)."""
        reg = self.regmap.register(full_name)
        value = self.stored[reg.address]
        for name, field_value in fields.items():
            value = reg.field(name).insert(value, field_value)
        self.stored[reg.address] = value


class RegisterAccess:
    """Read and write registers by name through a Bus."""

    def __init__(self, regmap, bus):
        self.regmap = regmap
        self.bus = bus

    def read_raw(self, full_name):
        return self.bus.read32(self.regmap.register(full_name).address)

    def read(self, full_name):
        reg = self.regmap.register(full_name)
        return reg.decode(self.bus.read32(reg.address))

    def write_raw(self, full_name, value):
        self.bus.write32(self.regmap.register(full_name).address, value)

    def write(self, full_name, **fields):
        reg = self.regmap.register(full_name)
        self.bus.write32(reg.address, reg.encode(**fields))

    def modify(self, full_name, **fields):
        """Read-modify-write. Not for registers with write-one-to-clear fields."""
        reg = self.regmap.register(full_name)
        value = self.bus.read32(reg.address)
        for name, field_value in fields.items():
            value = reg.field(name).insert(value, field_value)
        self.bus.write32(reg.address, value)
