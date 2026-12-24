"""Redraws the 1975 Mu-Tron III schematic (S/N above 02050) as SVG.

    pip install schemdraw==0.23
    python docs/schematic/draw.py

The SVGs next to this file are generated: edit this script, not them.
Reference designators and values follow the Musitronics drawing.
"""
from pathlib import Path

import schemdraw
import schemdraw.elements as e

HERE = Path(__file__).parent
schemdraw.use("svg")


class Sheet:
    def __init__(self, name):
        self.path = HERE / name
        self.d = schemdraw.Drawing(show=False)
        self.d.config(unit=2.5, fontsize=11, lw=1.5, bgcolor="white", margin=0.4)

    # Capacitor2 is polarised: its positive (straight) plate is on the `a` side.
    def two(self, cls, a, b, label="", loc="top", **kw):
        """A two-terminal part between points a and b."""
        self.d.add(cls(**kw).at(a).to(b).label(label, loc=loc))

    def wire(self, *pts):
        for a, b in zip(pts, pts[1:]):
            self.d.add(e.Line().at(a).to(b))

    def dot(self, *pts):
        for p in pts:
            self.d.add(e.Dot().at(p))

    def pin(self, p, label, loc):
        self.d.add(e.Dot(open=True).at(p).label(label, loc=loc))

    def gnd(self, p):
        self.d.add(e.Ground().at(p))

    def text(self, p, s, size=11, align="center"):
        self.d.add(e.Label().at(p).label(s, fontsize=size, halign=align))

    def amp(self, p, name, plus_on_top=False):
        """Op-amp whose upper input is at p; returns the output point."""
        a = e.Opamp().at(p)
        a = a.flip().anchor("in2") if plus_on_top else a.anchor("in1")
        self.d.add(a)
        self.text((p[0] + 0.98, p[1] - 0.78), name)
        return (p[0] + 2.165, p[1] - 0.625)

    def save(self):
        self.d.save(str(self.path))


def signal_path():
    s = Sheet("1-signal-path.svg")

    # A1: gain stage
    s.pin((0, 0), "INSTRUMENT", "left")
    s.two(e.ResistorVar, (0, 0), (3, 0), "GAIN\n1M CCW log")
    s.two(e.Resistor, (3, 0), (5.5, 0), "R2 3.3k")
    s.two(e.Capacitor2, (5.5, 0), (8, 0), "C1 4.7µF")
    s.wire((8, 0), (9, 0))
    out = s.amp((9, 0), "A1")
    a1 = (12, out[1])
    s.wire(out, a1)
    s.wire((8, 0), (8, 2.8))
    s.two(e.Resistor, (8, 1.4), (12, 1.4), "R4 120k")
    s.two(e.Capacitor, (8, 2.8), (12, 2.8), "C3 10pF")
    s.wire((12, 2.8), a1)
    s.wire((9, -1.25), (6, -1.25))
    s.two(e.Resistor, (8, -1.25), (8, -3.75), "R3\n120k", loc="bottom")
    s.two(e.Capacitor, (6, -1.25), (6, -3.75), "C2\n0.1µF", loc="bottom")
    s.gnd((8, -3.75)); s.gnd((6, -3.75))
    s.dot((8, 0), (8, 1.4), (12, 1.4), a1, (8, -1.25))

    # A2: summing amp, high-pass output
    s.two(e.Resistor, a1, (14.5, a1[1]), "R5 4.7k")
    s.wire((14.5, a1[1]), (16, a1[1]))
    out = s.amp((16, a1[1]), "A2", plus_on_top=True)
    hp = (19, out[1])
    s.wire(out, hp)
    s.wire((15, a1[1]), (15, 4.2))
    s.two(e.Resistor, (15, 4.2), (18, 4.2), "R9 12k")
    s.two(e.ResistorVar, (18, 4.2), (21, 4.2), "PEAK\n150k CW log")
    s.wire((16, -1.875), (15.3, -1.875), (15.3, -4.9))
    s.two(e.Resistor, (15.3, -3.4), (19, -3.4), "R7 22k")
    s.two(e.Resistor, (15.3, -4.9), (19, -4.9), "R8 22k", loc="bottom")
    s.dot((15, a1[1]), (15.3, -3.4), hp, (19, -3.4))

    # A3 and A4: integrators, each with an LDR across its 220k resistor
    def integrator(src, name, r, ldr, c, c_low):
        x, y = src
        s.wire(src, (x + 0.8, y))
        s.two(e.Resistor, (x + 0.8, y), (x + 4, y), r)
        s.wire((x + 0.8, y), (x + 0.8, y - 1.3))
        s.two(e.Photoresistor, (x + 0.8, y - 1.3), (x + 4, y - 1.3), ldr, loc="bottom")
        s.wire((x + 4, y - 1.3), (x + 4, y), (x + 5.2, y))
        o = s.amp((x + 5.2, y), name)
        s.wire((x + 5.2, y - 1.25), (x + 4.9, y - 1.25), (x + 4.9, y - 1.6))
        s.gnd((x + 4.9, y - 1.6))
        node = (x + 8.4, o[1])
        s.wire(o, node)
        l, r_ = x + 4.6, node[0]
        s.wire((l, y), (l, y + 2.9))
        s.two(e.Capacitor, (l, y + 1.5), (r_, y + 1.5), c, loc="bottom")
        s.two(e.Capacitor, (l, y + 2.9), (l + 2, y + 2.9), c_low)
        s.d.add(e.Switch().at((l + 2, y + 2.9)).to((r_, y + 2.9)).label("LOW closes"))
        s.wire((r_, y + 2.9), node)
        s.dot((x + 0.8, y), (x + 4, y), (l, y), (l, y + 1.5), (r_, y + 1.5), node)
        return node

    bp = integrator(hp, "A3", "R10 220k", "LDR 1", "C5 1800pF", "C4 2200pF")
    lp = integrator(bp, "A4", "R12 220k", "LDR 2", "C7 1800pF", "C6 2200pF")
    s.wire((21, 4.2), (bp[0], 4.2), (bp[0], bp[1]))
    s.dot((bp[0], hp[1] + 2.9))
    s.text((31.6, 3.4), "RANGE switch gangs both LOW contacts", 10)
    s.wire((19, -4.9), (lp[0], -4.9), lp)
    s.dot((lp[0], -4.9))

    # MODE switch, footswitch and output
    x = lp[0] + 1.5
    s.wire((lp[0], -4.9), (lp[0], -6), (x, -6))
    s.wire(bp, (bp[0], -6.8), (x, -6.8))
    s.wire(hp, (hp[0], -7.6), (x, -7.6))
    s.pin((x, -6), "LP", "top"); s.pin((x, -6.8), "BP", "top"); s.pin((x, -7.6), "HP", "bottom")
    s.wire((x + 1.6, -6.8), (x + 0.1, -7.5))
    s.dot((x + 1.6, -6.8))
    s.text((x + 1.5, -5.9), "MODE")
    s.wire((x + 1.6, -6.8), (x + 3, -6.8))
    s.pin((x + 3, -6.8), "IN", "top")
    s.wire(a1, (12, -8.8), (x + 3, -8.8))
    s.pin((x + 3, -8.8), "OUT", "bottom")
    s.wire((x + 4.6, -7.8), (x + 3.1, -8.7))
    s.dot((x + 4.6, -7.8))
    s.text((x + 5, -7.0), "FOOT SWITCH")
    s.two(e.Capacitor, (x + 4.6, -7.8), (x + 7.1, -7.8), "C10 15µF\nnon-polar", loc="bottom")
    s.two(e.Resistor, (x + 7.1, -7.8), (x + 9.6, -7.8), "R25 560Ω")
    s.pin((x + 9.6, -7.8), "AMPLIFIER", "right")
    s.wire((12, -8.8), (10, -8.8))
    s.dot((12, -8.8))
    s.pin((10, -8.8), "to C8, sheet 2", "left")
    s.save()


def envelope():
    s = Sheet("2-envelope-opto.svg")
    s.pin((0, 0), "from A1 output,\nsheet 1", "left")
    s.two(e.Capacitor2, (0, 0), (2.5, 0), "C8 2.2µF")
    s.wire((2.5, 0), (3.2, 0))
    s.two(e.Resistor, (3.2, 0), (6.5, 0), "R14 22k")
    s.wire((3.2, 0), (3.2, -1.5))
    s.d.add(e.Switch().at((3.2, -1.5)).to((4.7, -1.5)).label("DOWN\ncloses", loc="bottom"))
    s.two(e.Resistor, (4.7, -1.5), (6.5, -1.5), "R24 12k", loc="bottom")
    s.wire((6.5, -1.5), (6.5, 0), (8, 0))
    out = s.amp((8, 0), "A5")
    s.wire((8, -1.25), (7.6, -1.25), (7.6, -2))
    s.two(e.Resistor, (7.6, -2), (7.6, -4.5), "R15\n1M", loc="bottom")
    s.gnd((7.6, -4.5))
    s.wire((7, 0), (7, 2.8))
    a5, k = (10.6, out[1]), (13.4, out[1])
    s.wire(out, a5, (10.6, 1.4))
    s.two(e.Diode, (7, 1.4), (10.6, 1.4), "D1 1N914")
    s.two(e.Resistor, (7, 2.8), (13.4, 2.8), "R16 1M")
    s.two(e.Diode, a5, k, "D2 1N914")
    s.wire((13.4, 2.8), k)
    v = (13.4, -3.1)
    s.two(e.Resistor, k, v, "R17\n330Ω", loc="bottom")
    s.wire(v, (11.6, v[1]))
    s.two(e.Capacitor2, (11.6, v[1]), (11.6, -5.6), "C9 4.7µF", loc="top")
    s.gnd((11.6, -5.6))
    s.two(e.Resistor, v, (13.4, -5.6), "R18\n47k", loc="bottom")
    s.d.add(e.Vss().at((13.4, -5.6)).label("−9V"))
    s.dot((3.2, 0), (6.5, 0), (7, 0), (7, 1.4), a5, k, v)

    # A6: opto driver, with the DRIVE switch choosing its reference
    s.wire(v, (17, v[1]))
    s.two(e.Resistor, (17, v[1]), (20, v[1]), "R21 120k", loc="bottom")
    s.wire((20, v[1]), (21.5, v[1]))
    out = s.amp((21.5, v[1] + 1.25), "A6", plus_on_top=True)
    s.wire((15.8, v[1]), (15.8, -2.4), (17.8, -2.4))
    s.pin((17.8, -2.4), "UP", "bottom")
    s.wire((16.4, 1), (16.4, -1.2), (17.8, -1.2))
    s.pin((17.8, -1.2), "DOWN", "top")
    s.dot((19.6, -1.85))
    s.wire((19.6, -1.85), (17.9, -1.25))
    s.wire((19.6, -1.85), (21.5, -1.85))
    s.text((20.2, -1.1), "DRIVE")
    s.two(e.Resistor, (16.4, 3.5), (16.4, 1), "R19\n180k", loc="bottom")
    s.d.add(e.Vdd().at((16.4, 3.5)).label("+9V"))
    s.two(e.Resistor, (16.4, 1), (19.2, 1), "R20 120k")
    s.gnd((19.2, 1))
    top, bot = (25.4, out[1]), (25.4, -5)
    s.wire(out, top)
    s.two(e.LED, top, bot)
    s.wire((20.8, v[1]), (20.8, bot[1]))
    s.two(e.Resistor, (20.8, bot[1]), bot, "R22 120k", loc="bottom")
    s.two(e.Resistor, bot, (25.4, -7.5), "R23\nselected\nper opto", loc="bottom")
    s.gnd((25.4, -7.5))
    s.text((26.6, -3.4), "0805 opto: one light source,", 11, "left")
    s.text((26.6, -4.0), "LDR 1 and LDR 2 on sheet 1", 11, "left")
    s.dot((16.4, 1), (15.8, v[1]), (20.8, v[1]), bot)
    s.save()


def power():
    s = Sheet("3-power.svg")
    for y, name, ca, cb, rail, wirecol in (
        (2.5, "+", "C11 .01µF", "C12 .01µF", "+9V to pin 8 of each 4558", "red"),
        (-2.5, "−", "C13 .01µF", "C14 .01µF", "−9V to pin 4 of each 4558", "black"),
    ):
        # Battery's long plate (positive) is at its end point
        lo, hi = ((3, 0), (3, y)) if y > 0 else ((3, y), (3, 0))
        s.two(e.BatteryCell, hi, lo, "9V", loc="bottom")
        s.pin((0, y), f"ext. supply, {wirecol}", "left")
        s.wire((0, y), (5, y))
        s.d.add(e.Switch().at((5, y)).to((7, y)).label("POWER"))
        s.wire((7, y), (12.5, y))
        s.two(e.Capacitor, (9, y), (9, 0), ca)
        s.two(e.Capacitor, (11.5, y), (11.5, 0), cb)
        s.pin((12.5, y), rail, "right")
        s.dot((3, y), (9, y), (11.5, y))
    s.pin((0, 0), "ext. supply, white", "left")
    s.wire((0, 0), (12.5, 0))
    s.gnd((12.5, 0))
    s.dot((3, 0), (9, 0), (11.5, 0))
    s.save()


signal_path()
envelope()
power()
