#!/usr/bin/env python3
"""Render SurgeXXL's panel in Blender (Cycles): python3 tools/plates.py [page ids | knobs] [--samples N]

Needs the bpy module (pip install bpy). Writes art/plates/:
  <page>_off.png / <page>_on.png   the page without its knobs, every key dark / every key lit (1280 x 628)
  knob_<size>_<phase>_off/on.png   the knob standing still, its ring dark / fully lit, for PHASES positions of its grip
tools/panel_art.py cuts the keys out of the pages and turns the knob through its 128 positions.
"""
import json
import math
import os
import sys

import bpy
from mathutils import Matrix, Vector
from PIL import Image, ImageChops, ImageFilter, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import panel  # noqa: E402

OUT = os.path.join(panel.ROOT, "art", "plates")
FONT_FILE = os.path.join(panel.ROOT, "art", "fonts", "Roboto-Medium-latin.ttf")
RIBS, PHASES = 60, 8           # the grip has 60 ribs: it looks the same every 6 degrees, 8 steps between
SAMPLES = 64
FONT = None


SPUN = True          # the black centre, turned with fine lines


def mat(n,base,rough,metal=0,emit=None,es=0,aniso=0,bump=None,coat=0):
    m=bpy.data.materials.new(n);m.use_nodes=True;nt=m.node_tree;b=nt.nodes['Principled BSDF']
    b.inputs['Base Color'].default_value=(*base,1);b.inputs['Roughness'].default_value=rough;b.inputs['Metallic'].default_value=metal
    b.inputs['Coat Weight'].default_value=coat;b.inputs['Coat Roughness'].default_value=.08
    if emit:b.inputs['Emission Color'].default_value=(*emit,1);b.inputs['Emission Strength'].default_value=es
    if aniso:
        b.inputs['Anisotropic'].default_value=aniso;t=nt.nodes.new('ShaderNodeTangent');t.direction_type='RADIAL';t.axis='Z';nt.links.new(t.outputs[0],b.inputs['Tangent'])
    if bump:
        sc,st,dist=bump;tc=nt.nodes.new('ShaderNodeTexCoord');mp=nt.nodes.new('ShaderNodeMapping');mp.inputs['Scale'].default_value=sc
        no=nt.nodes.new('ShaderNodeTexNoise');no.inputs['Scale'].default_value=1;no.inputs['Detail'].default_value=6;bu=nt.nodes.new('ShaderNodeBump');bu.inputs['Strength'].default_value=st;bu.inputs['Distance'].default_value=dist
        g=nt.nodes.new('ShaderNodeNewGeometry');nt.links.new(g.outputs['Position'],mp.inputs[0]);nt.links.new(mp.outputs[0],no.inputs[0]);nt.links.new(no.outputs[0],bu.inputs['Height']);nt.links.new(bu.outputs[0],b.inputs['Normal'])
    return m


def link(o,m):
    bpy.context.scene.collection.objects.link(o);o.data.materials.append(m);return o
def rbox(x,y,w,h,z0,z1,r,m,bev=.03):
    pts=[]
    for cx,cy,a0 in((w-r,-r,90),(r,-r,180),(r,-h+r,270),(w-r,-h+r,360)):
        for i in range(9):
            a=math.radians(a0-90+90*i/8);pts.append((x+cx+r*math.cos(a),-y+cy+r*math.sin(a)))
    n=len(pts);me=bpy.data.meshes.new('b');me.from_pydata([(p[0],p[1],z0) for p in pts]+[(p[0],p[1],z1) for p in pts],[],[tuple(range(n,2*n))]+[(i,(i+1)%n,n+(i+1)%n,n+i) for i in range(n)]);me.update()
    o=link(bpy.data.objects.new('b',me),m);b=o.modifiers.new('v','BEVEL');b.width=bev;b.segments=4;b.limit_method='ANGLE';b.angle_limit=math.radians(50)
    for p in me.polygons:p.use_smooth=True
    return o
def arc(cx,cy,R,a,b,z,th,m):
    cu=bpy.data.curves.new('c','CURVE');cu.dimensions='3D';cu.bevel_depth=th;cu.bevel_resolution=5;cu.use_fill_caps=True;sp=cu.splines.new('POLY');n=max(3,int(abs(b-a)/3));sp.points.add(n)
    for i in range(n+1):
        t=math.radians(a+(b-a)*i/n);sp.points[i].co=(cx+R*math.sin(t),-cy+R*math.cos(t),z,1)
    return link(bpy.data.objects.new('c',cu),m)
def shape(cx,cy,rings,m,n=7,ang=0,N=196):
    v=[];f=[]
    for r,z,amp in rings:
        for i in range(N):
            t=2*math.pi*i/N;q=(1-math.cos(n*(t-ang)))/2;rr=r*(1-amp*q**1.6);v.append((rr*math.sin(t),rr*math.cos(t),z))
    k=len(rings)
    for j in range(k-1):
        for i in range(N):f.append((j*N+i,j*N+(i+1)%N,(j+1)*N+(i+1)%N,(j+1)*N+i))
    f.append(tuple((k-1)*N+i for i in range(N)));me=bpy.data.meshes.new('s');me.from_pydata(v,[],f);me.update()
    for p in me.polygons:p.use_smooth=True
    o=link(bpy.data.objects.new('s',me),m);o.location=(cx,-cy,0);e=o.modifiers.new('e','EDGE_SPLIT');e.split_angle=math.radians(55);return o
def N(m,t,**k):
    x=m.node_tree.nodes.new(t)
    for a,b in k.items():setattr(x,a,b)
    return x
def spun():
    m=mat('spun',(.02,.02,.02),.35,.0);L=m.node_tree.links.new;b=m.node_tree.nodes['Principled BSDF'];b.inputs['Specular IOR Level'].default_value=.2
    tc=N(m,'ShaderNodeTexCoord');sx=N(m,'ShaderNodeSeparateXYZ');at=N(m,'ShaderNodeMath',operation='ARCTAN2');L(tc.outputs['Object'],sx.inputs[0]);L(sx.outputs[0],at.inputs[0]);L(sx.outputs[1],at.inputs[1])
    mr=N(m,'ShaderNodeMapRange');mr.inputs[1].default_value=-math.pi;mr.inputs[2].default_value=math.pi;L(at.outputs[0],mr.inputs[0])
    cr=N(m,'ShaderNodeValToRGB');cr.color_ramp.interpolation='EASE'
    P=[(0,.60),(8,.80),(18,.50),(38,.55),(55,.97),(76,.96),(87,.26),(96,.40),(106,1.0),(126,.97),(145,.50),(166,.44),(187,.76),(200,.56),(218,.52),(238,.96),(256,.97),(268,.28),(277,.42),(286,1.0),(306,.98),(325,.52),(345,.46)]
    Q=sorted((((p+180)%360)/360,(.30+.62*v)**2.1) for p,v in P);Q=[(0,(.30+.62*.62)**2.1)]+Q+[(1,(.30+.62*.62)**2.1)];e=cr.color_ramp
    while len(e.elements)<len(Q):e.elements.new(.5)
    for i,(p,v) in enumerate(Q):e.elements[i].position=p
    for i,(p,v) in enumerate(Q):e.elements[i].color=(v,v*.985,v*.95,1)
    L(mr.outputs[0],cr.inputs[0])
    # fine turning lines, fading along the arc like real brushed metal
    cm=N(m,'ShaderNodeCombineXYZ');ln=N(m,'ShaderNodeVectorMath',operation='LENGTH');L(sx.outputs[0],cm.inputs[0]);L(sx.outputs[1],cm.inputs[1]);L(cm.outputs[0],ln.inputs[0])
    c2=N(m,'ShaderNodeCombineXYZ');k=N(m,'ShaderNodeMath',operation='MULTIPLY');k.inputs[1].default_value=230;L(ln.outputs['Value'],k.inputs[0]);k2=N(m,'ShaderNodeMath',operation='MULTIPLY');k2.inputs[1].default_value=0;L(at.outputs[0],k2.inputs[0]);L(k.outputs[0],c2.inputs[0]);L(k2.outputs[0],c2.inputs[1])
    no=N(m,'ShaderNodeTexNoise');no.inputs['Scale'].default_value=1;no.inputs['Detail'].default_value=3;L(c2.outputs[0],no.inputs[0])
    r2=N(m,'ShaderNodeMapRange');r2.inputs[1].default_value=.3;r2.inputs[2].default_value=.7;r2.inputs[3].default_value=.86;r2.inputs[4].default_value=1.08;L(no.outputs[0],r2.inputs[0])
    mx=N(m,'ShaderNodeVectorMath',operation='SCALE');L(cr.outputs[0],mx.inputs[0]);L(r2.outputs[0],mx.inputs['Scale']);L(mx.outputs[0],b.inputs['Emission Color']);b.inputs['Emission Strength'].default_value=.62;return m
def frame(x,y,w,h,t,z0,z1,r,m,sl=.05):
    def ring(o,z,rr):
        p=[]
        for cx,cy,a0 in((x+w-o,-(y+o),0),(x+o,-(y+o),90),(x+o,-(y+h-o),180),(x+w-o,-(y+h-o),270)):
            sx=-1 if a0 in(0,270) else 1;sy=-1 if a0 in(0,90) else 1
            for i in range(8):
                a=math.radians(a0+90*i/7);p.append((cx+sx*rr+rr*math.cos(a),cy+sy*rr+rr*math.sin(a),z))
        return p
    R=[ring(-t-.02,z0,r+.05),ring(-t,z1-.02,r+.04),ring(-t+.02,z1,r+.03),ring(-.02,z1,r+.01),ring(0,z1-.015,r),ring(sl,z0-.02,max(.02,r-.02))]
    k=len(R[0]);v=[q for g in R for q in g];f=[(j*k+i,j*k+(i+1)%k,(j+1)*k+(i+1)%k,(j+1)*k+i) for j in range(len(R)-1) for i in range(k)]
    me=bpy.data.meshes.new('f');me.from_pydata(v,[],f);me.update()
    for p in me.polygons:p.use_smooth=True
    o=link(bpy.data.objects.new('f',me),m);e=o.modifiers.new('e','EDGE_SPLIT');e.split_angle=math.radians(35);return o
def arcstrip(cx,cy,r0,r1,z0,z1,a0,a1,m):
    n=140;v=[];f=[]
    for i in range(n+1):
        t=math.radians(a0+(a1-a0)*i/n);v+=[(r0*math.sin(t),r0*math.cos(t),z0),(r1*math.sin(t),r1*math.cos(t),z1)]
    for i in range(n):f.append((2*i,2*i+1,2*i+3,2*i+2))
    me=bpy.data.meshes.new('as');me.from_pydata(v,[],f);me.update();o=link(bpy.data.objects.new('as',me),m);o.location=(cx,-cy,0);return o


def scene(view, scale):
    """view: (x0, x1, y0, y1) in page px, scale: image px per page px"""
    global FONT
    bpy.ops.wm.read_factory_settings(use_empty=True)
    s = bpy.context.scene
    s.render.engine = "CYCLES"
    s.cycles.samples = SAMPLES
    s.cycles.use_denoising = True
    s.cycles.max_bounces = 6
    s.view_settings.view_transform = "Standard"
    x0, x1, y0, y1 = view
    s.render.resolution_x, s.render.resolution_y = int((x1 - x0) * scale), int((y1 - y0) * scale)
    c = bpy.data.cameras.new("c")
    c.type = "ORTHO"
    c.ortho_scale = max(x1 - x0, y1 - y0) / 100
    o = bpy.data.objects.new("c", c)
    o.location = ((x0 + x1) / 200, -(y0 + y1) / 200, 20)
    s.collection.objects.link(o)
    s.camera = o
    w = bpy.data.worlds.new("w")
    s.world = w
    w.use_nodes = True
    w.node_tree.nodes["Background"].inputs[1].default_value = .05

    def area(loc, sx, sy, p, col):
        l = bpy.data.lights.new("a", "AREA")
        l.shape = "RECTANGLE"
        l.size, l.size_y, l.energy, l.color = sx, sy, p, col
        a = bpy.data.objects.new("a", l)
        a.location = loc
        a.rotation_euler = (Vector((6.4, -3.1, 0)) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
        s.collection.objects.link(a)
    area((2.5, 5.5, 6.5), 7, 1.2, 950, (1, .95, .88))
    area((11.5, 4.5, 4.5), 3, .7, 260, (1, .98, .95))
    area((-6, -2, 4), 1, 7, 240, (1, .9, .78))
    area((19, -4, 4), 1, 7, 200, (.9, .95, 1))
    area((6.4, -12, 4), 12, .6, 120, (1, .9, .8))
    FONT = bpy.data.fonts.load(FONT_FILE)


def materials():
    m = dict(
        panel=mat("panel", (.012, .0115, .011), .42, bump=((45, 45, 45), .55, .02)),
        plate=mat("plate", (.020, .019, .018), .40, .3, bump=((55, 55, 55), .5, .016)),
        rubber=mat("rubber", (.016, .0155, .0155), .44), polish=mat("polish", (.90, .90, .91), .13, 1),
        guide=mat("guide", (.10, .085, .075), .35, coat=.4), corem=mat("corem", (1, .8, .5), .5, emit=(1, .62, .16), es=1.5),
        gun=mat("gun", (.10, .10, .105), .26, 1), well=mat("well", (.001, .001, .001), .7),
        key=mat("key", (.017, .0165, .016), .42, bump=((120, 120, 120), .2, .005)),
        steel=mat("steel", (.86, .86, .85), .30, .55, emit=(1, .98, .95), es=.24),
        frost=mat("frost", (.6, .25, .04), .5, emit=(1, .30, .010), es=1.0), under=mat("under", (0, 0, 0), 1, emit=(1, .30, .015), es=11),
        glowt=mat("glowt", (.6, .3, .06), .5, emit=(1, .31, .015), es=1.0), glass=mat("glass", (.004, .002, .001), .6),
        cap=mat("cap", (.02, .02, .02), .35))
    b = m["cap"].node_tree.nodes["Principled BSDF"]
    b.inputs["Specular IOR Level"].default_value = .2
    return m


_ink = {}


def ink_width(s, fs):
    f = ImageFont.truetype(FONT_FILE, 400)
    b = f.getbbox(s)
    return (b[2] - b[0]) * fs / 400.0


_factor = []


def size_factor():
    """Blender's font size for letters of 1 unit em, as Pillow sets them (measured once on a long word)"""
    if not _factor:
        c = bpy.data.curves.new("ref", "FONT")
        c.body, c.font, c.size = "HAMBURGEFONTS", FONT, 1
        o = bpy.data.objects.new("ref", c)
        bpy.context.scene.collection.objects.link(o)
        bpy.context.view_layer.update()
        _factor.append(ink_width("HAMBURGEFONTS", 1) / o.dimensions.x)
        bpy.data.objects.remove(o)
    return _factor[0]


def letters(s, x, y, w, h, fs, align, m, z, ext, bev):
    """raised letters: their ink as wide as the font draws it at fs page px, so one character is as big as a word's"""
    if set(s) <= set("<>"):
        q, n, objs = .15, len(s), []
        for i, ch in enumerate(s):
            d = -1 if ch == "<" else 1
            cx = (x + w / 2) / 100 + (i - (n - 1) / 2) * q * 1.75
            P = [(-d * q * .8, q), (d * q, 0), (-d * q * .8, -q)]
            if d < 0:
                P = P[::-1]
            me = bpy.data.meshes.new("a")
            me.from_pydata([(a, b, 0) for a, b in P] + [(a, b, .05) for a, b in P], [],
                           [(5, 4, 3), (0, 3, 4, 1), (1, 4, 5, 2), (2, 5, 3, 0)])
            me.update()
            o = link(bpy.data.objects.new("a", me), m)
            o.location = (cx, -(y + h / 2) / 100, z)
            v = o.modifiers.new("v", "BEVEL")
            v.width, v.segments = .015, 3
            objs.append(o)
        return objs
    iw = ink_width(s, fs) / 100
    if iw > (w - 8) / 100:
        raise SystemExit("plates: %r is %.0f px wide, its place %.0f" % (s, iw * 100, w))
    c = bpy.data.curves.new("t", "FONT")
    c.body, c.font, c.extrude, c.resolution_u = s, FONT, ext, 6
    c.size = fs / 100 * size_factor()       # one size for every string: a "1" is as tall as the "LOAD" beside it
    o = link(bpy.data.objects.new("t", c), m)
    c.bevel_depth, c.bevel_resolution, c.offset = bev, 2, -bev * .45
    bpy.context.view_layer.update()
    xs = [v[0] for v in o.bound_box]
    cap = fs * .711 / 100
    left = {"center": (x + w / 2) / 100 - iw / 2, "left": x / 100}[align]
    o.location = (left - min(xs), -(y + h / 2) / 100 - cap / 2, z + ext)
    return [o]


def finish(path, scale):
    """the glow of what is lit, spreading over what lies round it"""
    bpy.context.scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    im = Image.open(path).convert("RGB")
    r, g, b = im.split()
    amb = ImageChops.subtract(r, b).point(lambda v: max(0, int((v - 110) * 1.7)))
    gl = Image.merge("RGB", (amb, amb.point(lambda v: int(v * .36)), amb.point(lambda v: int(v * .03))))
    for q, k in ((3, .42), (9, .34), (24, .20)):
        im = ImageChops.add(im, gl.filter(ImageFilter.GaussianBlur(q * scale)).point(lambda v: int(v * k)))
    im.save(path)


def page(pid, lit):
    t = panel.PAGE_IDS.index(pid)
    scene((0, 1280, 0, 628), 1)
    m = materials()
    rbox(-1, -1, 14.8, 8.3, -.4, 0, .01, m["panel"], .001)
    rbox(-.5, -.5, 13.8, 1.10, -.1, .06, .02, m["plate"], .03)
    texts = []
    for a in panel.ART[t]:
        if a[0] == "sec":
            _, x, y, w, h = a
            rbox(x / 100, y / 100, w / 100, h / 100, -.01, .05, .10, m["plate"], .028)
        elif a[0] == "text":
            texts.append(a)
        else:
            k, x, y, w, h = a[0], a[1] / 100, a[2] / 100, a[3] / 100, a[4] / 100
            z = .06 if y < .6 else (0 if k == "big" else .05)
            rbox(x, y, w, h, z - .03, z + .004, .05, m["glass"], .001)
            frame(x, y, w, h, *((.045, z, z + .15, .07) if k != "win" else (.03, z, z + .11, .06)), m["gun"], .05 if k != "win" else .035)
    for _, x, y, w, h, s, fs, align in texts:
        letters(s, x, y, w, h, fs, align, m["steel"], .06 if y < 60 else .05, .026, .009)
    for c in panel.controls(t):
        if c["kind"] == "seg":
            ks = list(zip(c["rects"], c["texts"]))
        elif c["kind"] == "key":
            ks = [((c["x"], c["y"], c["w"], c["h"]), c["text"])]
        else:
            continue
        for (px, py, pw, ph), s in ks:
            x, y, w, h = px / 100, py / 100, pw / 100, ph / 100
            z = .06 if y < .6 else .05
            rbox(x - .02, y - .02, w + .04, h + .04, z - .03, z + .004, .10, m["well"], .003)
            rbox(x + .025, y + .025, w - .05, h - .05, z, z + .17, .08, m["key"], .05)
            for o in letters(s, px, py - (4 if lit else 0), pw, ph, c["fs"], "center", m["glowt"] if lit else m["steel"], z + .168, .012, .006):
                o.visible_glossy = not lit
            if lit:
                b = min(.5, w * .3)
                rbox(x + w / 2 - b, y + h - .105, 2 * b, .035, z + .1, z + .178, .012, m["glowt"], .004).visible_glossy = False
    finish(os.path.join(OUT, "%s_%s.png" % (pid, "on" if lit else "off")), 1)


SHEET_COLS, SHEET_ROWS = 6, 13          # the name sheets: cells of 208 x 46 page px on the bare plate


def sheet(n):
    """names_<n>.png: raised names for the knobs whose name depends on a type; names_blank.png: the plate without them"""
    scene((0, 1280, 0, 628), 1)
    m = materials()
    rbox(-1, -1, 14.8, 8.3, -.01, .05, .10, m["plate"], .001)
    if n is not None:
        per = SHEET_COLS * SHEET_ROWS
        for i, s in enumerate(panel.type_names()[n * per:(n + 1) * per]):
            letters(s, 12 + (i % SHEET_COLS) * 210, 12 + (i // SHEET_COLS) * 46, 206, 42, panel.TYPE_FS, "center", m["steel"], .05, .026, .009)
    finish(os.path.join(OUT, "names_%s.png" % ("blank" if n is None else n)), 1)


def check_text():
    """every fixed text fits its place"""
    bad = []
    for t in range(len(panel.TABS)):
        its = [(a[5], a[3], a[6]) for a in panel.ART[t] if a[0] == "text"]
        for c in panel.controls(t):
            if c["kind"] == "seg":
                its += [(s, r[2] - 14, c["fs"]) for s, r in zip(c["texts"], c["rects"])]
            elif c["kind"] == "key" and not set(c["text"]) <= set("<>"):
                its.append((c["text"], c["w"] - 14, c["fs"]))
        bad += ["%s: %r %.0f > %.0f" % (panel.TABS[t], s, ink_width(s, fs), w - 8) for s, w, fs in its if ink_width(s, fs) > w - 8]
    bad += ["name %r %.0f" % (s, ink_width(s, panel.TYPE_FS)) for s in panel.type_names() if ink_width(s, panel.TYPE_FS) > 170]
    return bad


def knob(size, phase, lit):
    """at a place in the middle of the panel, without its white mark (panel_art draws it)"""
    R, cell = panel.KNOB[size]
    x, y, R = 6.4, 3.1, R / 100
    scene((640 - cell / 2, 640 + cell / 2, 310 - cell / 2, 310 + cell / 2), 2)
    m = materials()
    rbox(5, 1.5, 2.8, 3.2, -.01, .05, .10, m["plate"], .028)
    a = math.radians(360.0 / RIBS * phase / PHASES)
    rr, th = R * 1.075, R * .030
    for q0, q1, z0, z1 in ((rr - th * 2.1, rr - th * 1.5, .052, .072), (rr + th * 1.5, rr + th * 2.1, .072, .052)):
        arcstrip(x, y, q0, q1, z0, z1, -139, 139, m["gun"])
    arcstrip(x, y, rr - th * 1.6, rr + th * 1.6, .053, .053, -139, 139, m["well"])
    arc(x, y, rr, -136, 136, .050, th, m["guide"])
    if lit:
        arc(x, y, rr, -136, 136, .052, th * 1.04, m["frost"]).visible_glossy = False
        c = arc(x, y, rr, -135, 135, .052 + th * .62, th * .52, m["corem"])
        c.visible_glossy = c.visible_diffuse = False
        e = arc(x, y, rr, -136, 136, .13, th, m["under"])
        e.visible_glossy = e.visible_camera = False
    H, s = .16 + R * .55, R * .93
    shape(x, y, [(s, .05, 0), (s, .05 + R * .08, 0), (s * .995, .05 + R * .10, 0), (s * .990, .05 + R * .115, .020),
                 (s * .968, H - R * .20, .026), (s * .945, H - R * .10, .026), (s * .915, H - R * .035, .014),
                 (s * .885, H - R * .012, 0), (s * .865, H, 0), (s * .72, H + R * .006, 0), (s * .700, H, 0),
                 (s * .690, H - R * .02, 0), (s * .688, H - R * .14, 0)], m["rubber"], RIBS, a, N=RIBS * 28)
    c = s * .655
    shape(x, y, [(c, H - R * .13, 0), (c, H + R * .05, 0), (c * .992, H + R * .068, 0), (c * .955, H + R * .10, 0),
                 (c * .948, H + R * .102, 0)], m["polish"], 1, 0, N=360)
    shape(x, y, [(c * 1.045, H - R * .10, .030), (c * 1.045, H + R * .030, .030), (c * 1.02, H + R * .050, .012),
                 (c * .99, H + R * .052, 0)], m["polish"], RIBS, a, N=RIBS * 24)
    shape(x, y, [(c * .95, H + R * .103, 0), (c * .93, H + R * .098, 0), (c * .6, H + R * .070, 0), (c * .012, H + R * .055, 0)],
          spun() if SPUN else m["cap"], 1, 0, N=360)
    finish(os.path.join(OUT, "knob_%s_%d_%s.png" % (size, phase, "on" if lit else "off")), 2)


def main():
    global SAMPLES
    args = sys.argv[1:]
    if "--samples" in args:
        i = args.index("--samples")
        SAMPLES = int(args[i + 1])
        del args[i:i + 2]
    os.makedirs(OUT, exist_ok=True)
    if check_text():
        raise SystemExit("plates: too wide\n  " + "\n  ".join(check_text()))
    for a in args or ["knobs", "names"] + panel.PAGE_IDS:
        if a.startswith("knobs"):
            for size in panel.KNOB:
                if a in ("knobs", "knobs" + size):
                    for ph in range(PHASES):
                        for lit in (False, True):
                            knob(size, ph, lit)
        elif a == "names":
            sheet(None)
            for n in range(-(-len(panel.type_names()) // (SHEET_COLS * SHEET_ROWS))):
                sheet(n)
        else:
            page(a, False)
            SAMPLES, keep = max(16, SAMPLES * 2 // 3), SAMPLES
            page(a, True)
            SAMPLES = keep
        print("plates:", a, flush=True)


if __name__ == "__main__":
    main()
