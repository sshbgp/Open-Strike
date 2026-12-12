"""Blender 5.3 headless builder. Run on a factory scene in the project mirror."""
import bpy
import json
import random
from math import cos, sin, tau, pi
from pathlib import Path
from mathutils import Vector

root = Path(__file__).resolve().parents[2]
items = json.loads((root / "assets/maps/masilia.wmap").read_text())["objects"]
# The exported prop is placed at street height by Wrench.
street = next(o["z"] for o in items if o["id"] == "marseille")
for item in items:
    item["z"] -= street
rng = random.Random(13)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
cream, sand, clay, rose, yellow = "fff0cc", "d8b891", "bb5539", "e99f81", "efc164"
sea, blue, mint, iron, glass = "198ea1", "23557a", "468c83", "263643", "183443"
gold, white, brick, wood, grey = "ffbc34", "fffaf0", "994933", "985d37", "7c8587"
mats = {}
verts, faces, colors = [], [], []
origin, along, out = (0,0), (1,0), (0,1)


def frame(x=0, y=0, u=(1,0)):
    global origin, along, out
    origin, along, out = (x,y), u, (-u[1],u[0])


def solid(c, rings):
    start = len(verts)
    n = len(rings[0])
    for ring in rings:
        for x,y,z in ring:
            verts.append((origin[0]+x*along[0]+y*out[0], origin[1]+x*along[1]+y*out[1], z))
    faces.append(tuple(reversed(range(start,start+n))))
    for j in range(len(rings)-1):
        a = start+j*n
        for i in range(n):
            b = (i+1)%n
            faces.append((a+i,a+b,a+b+n,a+i+n))
    faces.append(tuple(range(len(verts)-n,len(verts))))
    colors.extend([c]*(2+n*(len(rings)-1)))


def box(c,x,y,z,w,d,h):
    solid(c, [[(x,y,t),(x+w,y,t),(x+w,y+d,t),(x,y+d,t)] for t in (z,z+h)])


def lathe(c,x,y,profile,n=12):
    solid(c, [[(x+r*cos(tau*i/n),y+r*sin(tau*i/n),z) for i in range(n)] for z,r in profile])


def finish(name):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(verts,[],faces)
    palette = list(dict.fromkeys(colors))
    for c in palette:
        if c not in mats:
            m = bpy.data.materials.new(c)
            m.diffuse_color = [pow(v/255,2.2) for v in bytes.fromhex(c)]+[1]
            m.use_nodes = True
            shader = m.node_tree.nodes.get("Principled BSDF")
            shader.inputs["Base Color"].default_value = m.diffuse_color
            shader.inputs["Roughness"].default_value = .82
            mats[c] = m
        mesh.materials.append(mats[c])
    mesh.polygons.foreach_set("material_index",[palette.index(c) for c in colors])
    ob = bpy.data.objects.new(name,mesh)
    scene.collection.objects.link(ob)
    verts.clear()
    faces.clear()
    colors.clear()
    frame()
    return ob


def label(text,x,y,z,size,c):
    font = bpy.data.curves.new(text,'FONT')
    font.body, font.size, font.align_x, font.extrude = text,size,'CENTER',0.35
    font.materials.append(mats[c])
    ob = bpy.data.objects.new(text,font)
    scene.collection.objects.link(ob)
    ob.location = (x,y,z)
    ob.rotation_euler.x = pi/2
    return ob


def facade(length,h,tint,trim,warehouse=False):
    bays = max(1,round(length/99))
    pitch = length/bays
    box(tint,0,-13,0,length,13,h)
    box(sand,0,-15,0,length,2,18)
    box(cream,0,-17,h-12,length,5,8)
    box(clay,0,-19,h-3,length,8,6)
    stories = max(1,round(h/118))
    for i in range(bays):
        x = (i+.5)*pitch
        if warehouse:
            box(sand,i*pitch,-19,0,9,7,h)
        for j in range(stories):
            z = j*h/stories
            if j == 0:
                box(trim,x-36,-16,0,72,4,91)
                for k in (-30,2):
                    box(glass,x+k,-17,13,28,2,64)
                if warehouse:
                    for k in range(12):
                        box(iron,x-34,-18,3+7*k,68,2,6)
                else:
                    for k in range(8):
                        c = cream if k%2 else trim
                        a = x-40+k*10
                        solid(c,[[(a,-44,85),(a+10,-44,85),(a+10,-13,99),(a,-13,99)],
                                 [(a,-44,88),(a+10,-44,88),(a+10,-13,102),(a,-13,102)]])
                        box(c,a,-44,79,10,2,7)
                continue
            z += 13
            box(cream,x-24,-16,z,48,4,76)
            box(glass,x-20,-17,z+4,40,2,68)
            box(cream,x-1,-18,z+4,2,2,68)
            box(cream,x-20,-18,z+45,40,2,2)
            box(cream,x-27,-21,z-3,54,9,5)
            if not warehouse:
                for a in (x-42,x+24):
                    box(trim,a,-16,z,18,4,74)
                    for b in (7,55):
                        box(iron,a,-17,z+b,18,1,2)
                if j == 1 and i%2 == 0:
                    box(sand,x-34,-36,z-5,68,24,5)
                    box(iron,x-34,-36,z+31,68,2,3)
                    for k in range(10):
                        box(iron,x-33+7*k,-36,z,1.4,2,32)
                    lathe(clay,x+19,-26,[(z,6),(z+14,9)])
                    lathe("558445",x+19,-26,[(z+12,6),(z+22,12),(z+32,3)])


def house(x,y,w,d,h,dock=False):
    tint = brick if dock else rng.choice([rose,yellow,cream,sand,"f0b592"])
    trim = rng.choice([blue,mint,brick,"547569"])
    box(tint,x,y,0,w,d,h)
    for a,b,u,length in [(x,y,(1,0),w),(x+w,y+d,(-1,0),w),
                         (x+w,y,(0,1),d),(x,y+d,(0,-1),d)]:
        # No projecting balconies or awnings through a shared party wall.
        if any(other["material"] == "nodraw" and other["id"] != "quai" and
               other["x"] <= a+u[0]*length/2+u[1] < other["x"]+other["w"] and
               other["y"] <= b+u[1]*length/2-u[0] < other["y"]+other["d"]
               for other in items):
            continue
        frame(a,b,u)
        facade(length,h,tint,trim,dock)
    frame()
    for i in range(12):
        t = i/12
        box(clay if i%2 else "ce6947",x-5,y-5+t*(d+10),h,w+10,(d+10)/12,5+min(i,11-i)*6)
    box(sand,x+38,y+42,h,25,24,58)
    box(brick,x+35,y+39,h+54,31,30,7)


for o in items:
    name = o["id"]
    x,y,w,d,h = (o[k] for k in ("x","y","w","d","h"))
    if o["kind"] != "brush" or o["material"] != "nodraw" or name.startswith("rail_"):
        continue
    if name in ("north","west","east"):
        for i in range(6):
            height = h+rng.randrange(0,170)
            if name == "north":
                house(x+i*400,y,399,250,height)
            else:
                house(-1440 if name=="west" else 1200,y+i*300,240,299,height,name=="east" and i<4)
            finish(f"{name} {i+1}")
        continue
    if name.startswith(("cargo","crate")):
        c = (blue if w>d else brick) if h>100 else wood
        box(c,x,y,0,w,d,h)
        for z in (2,h-8):
            box(iron,x-1,y-1,z,w+2,d+2,6)
        for a,b,u,l in [(x,y,(1,0),w),(x+w,y+d,(-1,0),w),(x+w,y,(0,1),d),(x,y+d,(0,-1),d)]:
            frame(a,b,u)
            for k in range(3,l-3,13):
                box(c if h>100 else sand,k,-2,7,5,3,h-15)
            box(cream,9,-3,h-28,28,2,13)
    elif name in ("fort","bastion","quai"):
        box(sand,x,y,0,w,d,h)
        box(cream,x-2,y-2,h-6,w+4,d+4,6)
        if name != "quai":
            for i in range(0,w-20,48):
                box(cream,x+i,y,h,24,d,17)
            for z in range(10,h-10,18):
                box("b59270",x-1,y-1,z,w+2,d+2,1)
        else:
            for a in range(-1150,1200,180):
                lathe(iron,a,-900,[(37,10),(40,10),(41,6),(54,6),(55,9),(59,9)])
    else:
        house(x,y,w,d,h,name=="docks")
    finish(name)
    if name in ("cafe","halles","docks","savon","kiosque","mairie"):
        title = dict(cafe="CAFÉ DU PORT",halles="LES HALLES",docks="LA JOLIETTE",
                     savon="SAVONNERIE",kiosque="POISSONS",mairie="LE PANIER")[name]
        box(iron,x+4,y-22,102,w-8,10,26)
        finish(title+" sign")
        label(title,x+w/2,y-23,107,21,cream)

# Passage du Port. Open steel doors fold back along the tiled walls.
for x in (-498,498):
    for y in (-319,-224):
        box(mint,x-8,y,-119,16,3,87)
        box(cream,x-10,y,-35,20,4,3)
    box(mint,x-10,-320,-34,20,100,3)
    a = x+8 if x<0 else x-54
    box(blue,a,-319,-119,46,3,84)
    box(glass,a+5,-315,-80,36,1,35)
    box(gold,a+6,-314,-84,9,2,2)
    for y in (-353,-192):
        box(sand, -780 if x<0 else 516,y,0,264,5,3)
        box(iron, -780 if x<0 else 516,y,38,264,4,3)
        for k in range(7):
            box(iron,(-780 if x<0 else 516)+k*43,y,2,3,4,36)
for y in (-350,-192):
    box(mint,-515,y,-119,1030,2,38)
    box(cream,-515,y,-81,1030,2,4)
    for x in range(-480,500,96):
        box(sand,x,y-2,-119,7,6,98)
        box(sand,x,-350,-27,7,160,6)
for x in range(-400,401,200):
    box(iron,x-21,-279,-31,42,18,8)
    box(cream,x-18,-276,-33,36,12,2)
finish("Tunnel du Vieux-Port")
for x in (-510,510):
    box(blue,x-5,-342,0,10,144,6)
    box(iron,x-3,-342,0,6,6,113)
    box(iron,x-3,-204,0,6,6,113)
    box(blue,x-5,-342,96,10,144,20)
    finish("Passage du Port")
    sign = label("TUNNEL DU PORT",x+(-6 if x<0 else 6),-270,101,12,cream)
    sign.rotation_euler.z = -pi/2 if x<0 else pi/2

# Limestone paving along the quays and around the shops.
for row in range(5):
    for col in range(40):
        box(rng.choice([sand,"cbb497","e1caac"]),-1200+col*60,-899+row*32,0,59,31,.14)
for o in items:
    if o["id"] in ("cafe","panier","savon","halles","mairie","kiosque","moulins"):
        x,y,w,d = (o[k] for k in ("x","y","w","d"))
        box("c7b498",x-40,y-40,0,w+80,d+80,.16)
        for k in range(0,w+60,32):
            box(cream,x-40+k,y-41,.16,31,7,.1)
finish("Promenade")
for x,y,end in [(148,530,680),(270,530,680)]:
    lo, hi = sorted((y,end))
    box(iron,x,lo,219,1,hi-lo,1)
    for k,c in enumerate([cream,blue,rose,white,mint]):
        box(c,x,lo+8+k*27,184+k%3*8,1,23,36-k%3*8)
finish("Linge")

# Site paint is flush with the playable ground.
for o in items:
    if o["kind"].startswith("bombsite"):
        x,y,w,d = (o[k] for k in ("x","y","w","d"))
        for a in (x,x+w-5):
            box(gold,a,y,.2,5,d,.3)
        for b in (y,y+d-5):
            box(gold,x,b,.2,w,5,.3)
        finish("Paint "+o["property"])
        label(o["property"],x+74,y+120,.6,125,gold)
        bpy.data.objects[o["property"]].rotation_euler.x = 0

# Vieux-Port. Tapered hulls, rigging, cabins and broken reflections.
box(sea,-3600,-3600,-42,7200,2700,10)
for i in range(650):
    box(rng.choice(["6ec6cc","328899","47aaba"]),rng.randrange(-2800,2800),
        rng.randrange(-2600,-940),-31.9,rng.randrange(14,124),rng.randrange(2,7),.1)
finish("Vieux-Port")
for i in range(11):
    frame(-1430+280*i,-rng.randrange(1210,1750))
    def hull(z,s):
        return [(a*s,b*s,z) for a,b in [(-46,-125),(46,-125),(52,40),(35,114),(0,164),(-35,114),(-52,40)]]
    solid(white,[hull(-39,.75),hull(13,1)])
    solid([blue,clay,mint][i%3],[hull(13,1),hull(21,1.02)])
    box(cream,-34,-78,21,68,104,35)
    box(glass,-35,-77,38,70,105,14)
    box(white,-40,-84,55,80,116,6)
    top = rng.randrange(245,420)
    lathe(iron,0,36,[(21,3),(top,2)],8)
    if i%3==0:
        solid(cream,[[(-2,42,70),(-2,145,70),(-2,42,top-5)],[(2,42,70),(2,145,70),(2,42,top-5)]])
    box(clay,0,36,top-20,38,1,18)
    finish(f"Pointu {i+1}")

# La Bonne Mère across the basin, with striped stonework, domes and a gilt figure.
for i in range(28):
    lathe(rng.choice(["877e68","68775a","92846c"]),rng.randrange(-2000,2000),-3100,
          [(-60,780),(rng.randrange(140,340),380),(rng.randrange(350,490),100)],9)
finish("Collines")
frame(-380,-2960)
box(sand,-530,-180,300,1060,360,240)
for i in range(15):
    c = cream if i%2==0 else grey
    box(c,-350,-110,540+i*14,680,220,14)
    box(c,170,-130,750+i*14,140,170,14)
for x in range(-310,150,76):
    box(iron,x,-113,587,42,5,112)
    lathe(mint,x+20,0,[(750,49),(774,43),(798,10)])
for x in (185,225,265):
    box(iron,x,-134,814,27,6,104)
for z in (744,950,980):
    box(cream,154,-144,z,172,198,16)
lathe(mint,-114,0,[(750,118),(822,112),(874,80),(910,18)])
lathe(gold,-114,0,[(904,9),(959,9)])
box(gold,-144,-4,936,60,8,8)
lathe(cream,240,-45,[(993,74),(1050,54),(1070,60)])
lathe(gold,240,-45,[(1070,51),(1156,24),(1190,38),(1204,17),(1226,21),(1246,12)])
lathe(gold,210,-45,[(1180,12),(1215,16),(1230,5)])
finish("Notre-Dame de la Garde")

# Harbour gantry on the Joliette skyline.
for x in (1410,1920):
    lathe(gold,x,-1190,[(-47,75),(50,56),(570,24)])
    box(gold,x-80,-1270,522,160,160,90)
    box(glass,x-84,-1274,566,168,168,32)
    for z in (630,690):
        box(gold,x-810,-1210,z,1060,38,14)
    for k in range(-810,250,59):
        box(gold,x+k,-1200,640,8,12,52)
    box(iron,x-680,-1190,320,4,4,310)
    box(gold,x-700,-1210,300,45,38,29)
    finish("Grue")

bpy.ops.object.select_all(action='SELECT')
bpy.context.view_layer.objects.active = scene.objects[0]
bpy.ops.object.convert(target='MESH')
bpy.ops.export_scene.gltf(filepath=str(root/"assets/models/map/masilia.glb"),export_format='GLB')
for o in items:
    if o["kind"] == "brush" and o["material"] in ("asphalt","concrete"):
        box("b8ad99" if o["material"]=="asphalt" else grey, *(o[k] for k in ("x","y","z","w","d","h")))
        finish("Preview • "+o["id"])
scene.render.engine = 'BLENDER_WORKBENCH'
shade = scene.display.shading
scene.world = bpy.data.worlds.new("Mistral")
scene.world.color = (.31,.63,.95)
shade.background_type = 'WORLD'
shade.light, shade.color_type = 'STUDIO','MATERIAL'
shade.show_cavity = True
shade.show_shadows = True
scene.view_settings.exposure = 0.85
shade.cavity_type = 'BOTH'
scene.render.resolution_x, scene.render.resolution_y = 1500,1000
scene.render.resolution_percentage = 100
scene.view_settings.view_transform = 'Standard'
bpy.ops.object.camera_add(location=(630,2410,2210))
cam = scene.camera = bpy.context.object
cam.data.clip_end = 20000
cam.data.lens = 30
cam.rotation_euler = (Vector((0,-690,370))-cam.location).to_track_quat('-Z','Y').to_euler()
for screen in bpy.data.screens:
    for area in screen.areas:
        if area.type == 'VIEW_3D':
            space = area.spaces.active
            space.clip_end = 30000
            space.region_3d.view_distance = 3200
            space.shading.color_type = 'MATERIAL'
            space.overlay.show_overlays = False
bpy.ops.wm.save_as_mainfile(filepath=str(root.parent/"Masilia.blend"))
scene.render.filepath = str(root.parent/"Masilia.png")
bpy.ops.render.render(write_still=True)

cam.location = (-304, -325, 72)
cam.data.lens = 23
cam.rotation_euler = (Vector((-580,-2850,525))-cam.location).to_track_quat('-Z','Y').to_euler()
scene.render.filepath = str(root.parent/"Masilia-street.png")
bpy.ops.render.render(write_still=True)

cam.location = (-555,-270,-58)
cam.rotation_euler = (Vector((490,-270,-65))-cam.location).to_track_quat('-Z','Y').to_euler()
scene.render.filepath = str(root.parent/"Masilia-tunnel.png")
bpy.ops.render.render(write_still=True)
