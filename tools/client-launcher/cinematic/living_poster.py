"""Animate the original BingSang tunnel painting as a layered 2D scene."""
from __future__ import annotations

import argparse
from hashlib import file_digest
import json
import math
from pathlib import Path

import cv2
import numpy as np
from PIL import Image, ImageDraw


W, H, FPS, COUNT = 1152, 649, 24, 288
TAU = math.tau

# Coordinates refer to the normalized 1152x649 no-flash master painting.
# All displacements and projectile cues are screen pixels.
SHOTS = {
    "gign": (12, 17, 24, 49, 55, 62, 95, 99, 109, 139, 145, 151, 180, 186, 193, 220, 225, 238, 265, 270),
}
POSTER = 0

# Outlines were traced against the original master and intersect its naturally
# dark silhouettes. They keep the gate, railings and armor-detail grain stable.
LEAD_OUTLINE = [
    (472,357),(488,351),(507,353),(525,356),(538,369),(545,385),
    (570,385),(594,404),(604,425),(614,453),(608,474),(596,480),
    (585,461),(573,443),(566,425),(562,458),(564,494),(548,518),
    (541,544),(529,570),(526,599),(514,618),(495,616),(485,605),
    (488,577),(487,552),(479,531),(465,524),(459,509),(451,500),
    (452,482),(443,473),(435,458),(436,441),(446,420),(458,399),
    (469,395),(467,379),(468,366),
]
SIREN_HORN_OUTLINE = [
    (681,47),(694,47),(699,52),(723,64),(746,63),(750,54),(756,55),
    (760,64),(760,78),(773,83),(792,81),(809,75),(817,75),(824,80),
    (828,101),(820,119),(809,117),(790,110),(770,104),(757,106),
    (757,131),(767,148),(750,151),(737,144),(741,119),(743,98),
    (738,85),(719,82),(697,89),(686,89),(680,81),(676,64),
]


def clamp(t):
    return max(0., min(1., t))


def smooth(t):
    t = clamp(t)
    return t*t*(3-2*t)


def beat(n, first, last):
    t = (n - first) % COUNT / (last - first)
    return 0. if t >= 1 else math.sin(math.pi*t)**2


def triangle(n, peaks):
    for (first, a), (last, b) in zip(peaks, peaks[1:]):
        if first <= n <= last:
            return a + (b-a)*smooth((n-first)/(last-first))
    return peaks[-1][1]


def stepped_age(n, key):
    return min((n - i) % COUNT for i in SHOTS[key])


def rgb_image(path, size):
    with Image.open(path) as source:
        if abs(source.width / source.height - W / H) > .01:
            raise ValueError(f"Painting {path.name!r} must match the 16:9 stage")
        return source.convert("RGB").resize(size, Image.Resampling.LANCZOS)


class Rig:
    """Feathered affine deformation confined to a painted subject."""
    def __init__(self, w, h, cx, cy, rx, ry, falloff=.66, pivot=None, roll=0.):
        self.center = cx, cy
        self.pivot = pivot or self.center
        sx, sy = w/W, h/H
        self.x0, self.y0 = x0, y0 = max(0, math.floor((cx-rx)*sx)), max(0, math.floor((cy-ry)*sy))
        x1, y1 = min(w, math.ceil((cx+rx)*sx)+1), min(h, math.ceil((cy+ry)*sy)+1)
        self.area = np.s_[y0:y1, x0:x1]
        yy, xx = np.ogrid[y0:y1, x0:x1]
        u, v = (xx.astype(np.float32)/sx-cx), (yy.astype(np.float32)/sy-cy)
        if roll:
            a, b = math.cos(roll), math.sin(roll)
            u, v = a*u+b*v, a*v-b*u
        radius = np.sqrt((u/rx)**2 + (v/ry)**2)
        factor = np.clip((1-radius)/(1-falloff), 0, 1)
        self.weight = factor*factor*(3-2*factor)
        yy_full, xx_full = np.ogrid[y0:y1, x0:x1]
        self.stage_x = xx_full.astype(np.float32)
        self.stage_y = yy_full.astype(np.float32)
        self.sx, self.sy = sx, sy

    def apply(self, map_x, map_y, dx=0., dy=0., turn=0., expand_x=0., expand_y=0.):
        weight = self.weight
        angle = -turn
        sine, cosine = math.sin(angle), math.cos(angle)
        px, py = self.pivot[0]*self.sx, self.pivot[1]*self.sy
        vx = self.stage_x-px-dx*self.sx
        vy = self.stage_y-py-dy*self.sy
        scale_x = np.maximum(.88, 1. + expand_x*weight)
        scale_y = np.maximum(.88, 1. + expand_y*weight)
        source_x = px+(cosine*vx-sine*vy)/scale_x
        source_y = py+(sine*vx+cosine*vy)/scale_y
        map_x[self.area] += (source_x-self.stage_x)*weight
        map_y[self.area] += (source_y-self.stage_y)*weight


class Poster:
    def __init__(self, master, firing, clean, width, height):
        self.w, self.h, self.sx, self.sy = width, height, width/W, height/H
        self.size = width, height
        self.master, self.firing = master, firing
        paint, self.guard = self.make_guard_layers(clean)
        paint, self.lead = self.cut_figure(paint,LEAD_OUTLINE,3.3,5,3)
        self.paint, self.horn = self.cut_figure(paint,SIREN_HORN_OUTLINE,1.9,6,8)
        y, x = np.indices((height,width), dtype=np.float32)
        self.x = x
        self.y = y
        rig = lambda *a, **kw: Rig(width,height,*a,**kw)
        self.parts = {
            "siren": rig(749,184,98,160,.48,pivot=(746,293)),
            "siren_arm": rig(697,259,51,84,.52,roll=.28,pivot=(719,176)),
            "siren_other_arm": rig(799,251,45,89,.59,pivot=(774,174)),
            "pale": rig(461,200,83,67,.45,pivot=(437,235)),
            "pale_head": rig(491,183,48,53,.55,pivot=(470,205)),
            "pale_elbow": rig(466,215,42,40,.44,pivot=(484,185)),
            "beast": rig(971,263,174,77,.48,pivot=(1051,271)),
            "beast_jaw": rig(867,288,72,43,.58,pivot=(902,277)),
            "beast_claw": rig(990,301,65,36,.54,pivot=(1019,291)),
            "smiler": rig(1002,137,76,51,.54,pivot=(1006,141)),
            "smiler_lower": rig(1005,153,48,24,.55,pivot=(1006,138)),
            "left_runner": rig(397,439,70,115,.50,pivot=(396,478)),
            "right_runner": rig(641,445,63,100,.45,pivot=(631,465)),
            "mid_left": rig(568,402,49,49,.47,pivot=(573,426)),
            "mid_right": rig(726,413,67,75,.48,pivot=(733,442)),
            "mid_back": rig(827,389,48,75,.50,pivot=(815,418)),
            "distant": rig(712,355,244,38,.50),
            "sas_breath": rig(1076,383,111,85,.50,pivot=(1100,428)),
            "ground": rig(553,581,246,78,.42),
        }
        self.fog = self.make_fog()
        self.muzzle_mask = self.make_flash()
        base_flicker = np.exp(-((x/self.sx-1121)/69)**2-((y/self.sy-94)/63)**2).astype(np.float32)
        self.lamp = base_flicker * (self.paint[...,0] / 255.)**2
        self.vanishing = np.exp(-((x/self.sx-735)/213)**2-((y/self.sy-314)/113)**2).astype(np.float32)

    def cut_figure(self, picture, outline, softness, padding, margin):
        # Render the inverse background once. Only the thin strip revealed by
        # the next pose is ever visible, so the original artwork stays dominant.
        mask = np.zeros(picture.shape[:2],np.uint8)
        vertices = np.array([(round(x*self.sx),round(y*self.sy)) for x,y in outline],np.int32)
        cv2.fillPoly(mask,[vertices],255,lineType=cv2.LINE_AA)
        alpha = cv2.GaussianBlur(mask,(0,0),softness)
        inpaint_mask = cv2.dilate(mask,cv2.getStructuringElement(cv2.MORPH_ELLIPSE,(2*padding+1,)*2))
        x,y,w,h = cv2.boundingRect(inpaint_mask)
        x0,y0 = max(0,x-2*margin), max(0,y-2*margin)
        x1,y1 = min(self.w,x+w+2*margin), min(self.h,y+h+2*margin)
        cut = np.s_[y0:y1,x0:x1]
        replace = cv2.inpaint(picture[cut],inpaint_mask[cut],3,cv2.INPAINT_TELEA)
        blended = picture.copy()
        cover = cv2.GaussianBlur(inpaint_mask[cut],(0,0),1.1).astype(np.float32)[...,None]/255.
        blended[cut] = np.rint(picture[cut]*(1-cover)+replace*cover).astype(np.uint8)
        rgba = np.dstack((picture[cut].astype(np.float32)*alpha[cut][...,None]/255.,
                          alpha[cut].astype(np.float32)))
        return blended,(rgba,x0,y0)

    def composite_figure(self, picture, layer, pivot, pose, camera):
        source,x0,y0 = layer
        angle,dx,dy,scale = pose
        transform = self.affine(angle,dx,dy,scale,pivot,camera)
        transform[:,2] += transform[:,:2] @ [x0,y0]
        # Limit the composite to the transformed cel rectangle.
        h,w = source.shape[:2]
        bounds = transform @ np.array([[0,w,0,w],[0,0,h,h],[1,1,1,1]],np.float32)
        left,top = np.maximum(np.floor(bounds.min(axis=1)).astype(int),0)
        right,bottom = np.minimum(np.ceil(bounds.max(axis=1)).astype(int),(self.w,self.h))
        if right <= left or bottom <= top:
            return
        transform[:,2] -= (left,top)
        fg = cv2.warpAffine(source,transform,(right-left,bottom-top),flags=cv2.INTER_LINEAR)
        area = np.s_[top:bottom,left:right]
        a = fg[...,3:4]/255.
        picture[area] = np.clip(np.rint(picture[area]*(1-a)+fg[...,:3]),0,255).astype(np.uint8)

    def figures_pose(self,n):
        t = n*TAU/COUNT
        pressure = beat(n,16,99) + .92*beat(n,129,212) + .82*beat(n,214,288)
        stagger = beat(n,34,80) - beat(n,109,160) + .85*beat(n,178,237)
        horn = (.048*math.sin(2*t) - .038*stagger, 3.8*stagger,
                -4.5*pressure + 1.8*math.sin(3*t), 1.0 + .017*pressure)
        lead = (.039*math.sin(5*t)+.052*pressure, -4.*pressure + 2.8*math.sin(5*t),
                pressure*10 + 2.8*math.sin(5*t)**2, 1 + pressure*.043)
        return horn,lead

    def make_guard_layers(self, vacancy):
        full = np.array(rgb_image(self.master,self.size))
        without = np.array(rgb_image(vacancy,self.size))
        difference = np.max(np.abs(full.astype(np.int16)-without),axis=2)
        bounds = [(742,440),(776,426),(803,421),(845,424),(844,400),(855,376),
                  (877,359),(905,352),(934,356),(957,373),(972,401),(968,425),
                  (995,432),(1024,445),(1048,464),(1090,491),(1117,528),
                  (1152,544),(1152,649),(729,649),(748,621),(777,602),
                  (786,565),(781,528),(790,488),(777,477),(755,466)]
        roi = np.zeros(full.shape[:2], dtype=np.uint8)
        pixels = np.array([(round(x*self.sx),round(y*self.sy)) for x,y in bounds],dtype=np.int32)
        cv2.fillPoly(roi,[pixels],255)
        delta = (difference >= 12).astype(np.uint8)*255 & roi
        kernel = cv2.getStructuringElement(cv2.MORPH_ELLIPSE,(11,11))
        joined = cv2.morphologyEx(delta,cv2.MORPH_CLOSE,kernel)
        contours,_ = cv2.findContours(joined,cv2.RETR_EXTERNAL,cv2.CHAIN_APPROX_SIMPLE)
        if not contours:
            raise ValueError("The companion painting does not match the forward guard")
        joined.fill(0)
        cv2.drawContours(joined,[max(contours,key=cv2.contourArea)],-1,255,cv2.FILLED)
        guard_mask = cv2.GaussianBlur(cv2.dilate(joined,np.ones((7,7),dtype=np.uint8)),(0,0),1.65)
        support = cv2.GaussianBlur(cv2.dilate(joined,np.ones((19,19),dtype=np.uint8)),(0,0),2.2)
        alpha = guard_mask.astype(np.float32)/255.
        backing = support.astype(np.float32)/255.
        plate = np.clip(np.rint(full + (without.astype(np.float32)-full)*backing[...,None]),0,255).astype(np.uint8)
        # Warp premultiplied color so the edges never gain a dark fringe.
        sprite = np.dstack((full.astype(np.float32)*alpha[...,None],guard_mask.astype(np.float32)))
        return plate, sprite

    def guard_pose(self,n):
        t = n*TAU/COUNT
        age = stepped_age(n,"gign")
        kick = (1.,.77,.39,.14)[age] if age < 4 else 0.
        duck = beat(n,65,99) + .81*beat(n,197,239)
        turn = .011*math.sin(2*t) + .042*kick - .062*duck
        dx = 1.7*math.sin(3*t) + 5.7*kick + 7.5*duck
        dy = 2.1*math.sin(4*t) + 1.8*kick + 11.8*duck
        return turn,dx,dy

    def guard_transform(self,n,camera):
        return self.affine(*self.guard_pose(n),1.,(965.,521.),camera)

    def affine(self,turn,dx,dy,scale,pivot,camera):
        sine, cosine = math.sin(turn)*scale, math.cos(turn)*scale
        px, py = pivot
        zx = px - px*cosine + py*sine + dx
        zy = py - px*sine - py*cosine + dy
        zoom, cx, cy = camera
        return np.array(((zoom*cosine, -zoom*sine*self.sx/self.sy, (zx*zoom+cx*(1-zoom))*self.sx),
                         (zoom*sine*self.sy/self.sx, zoom*cosine, (zy*zoom+cy*(1-zoom))*self.sy)),dtype=np.float32)

    def paint_guard(self,target,transform):
        sprite = cv2.warpAffine(self.guard,transform,self.size,flags=cv2.INTER_LINEAR)
        alpha = sprite[...,3:4]/255.
        return np.clip(np.rint(target*(1.-alpha)+sprite[...,:3]),0,255).astype(np.uint8)

    def shot_origin(self,transform):
        tip = transform @ np.array([758*self.sx,447*self.sy,1.],dtype=np.float32)
        receiver = transform @ np.array([818*self.sx,459*self.sy,1.],dtype=np.float32)
        p, q = tip / (self.sx,self.sy), receiver / (self.sx,self.sy)
        v = p-q
        return tuple(p), tuple(v/np.linalg.norm(v))

    def make_fog(self):
        rng = np.random.default_rng(3902)
        fine = np.zeros((192,288),dtype=np.float32)
        for i, weight in ((7,.90),(14,.31),(31,.10),(71,.029)):
            grid = rng.uniform(0,1,(i,i*2)).astype(np.float32)
            fine += weight * cv2.resize(grid,fine.shape[::-1],interpolation=cv2.INTER_CUBIC)
        return fine

    def make_flash(self):
        # Use the companion firing painting for the diffuse part of the blast.
        # Limit the difference to a small anchored patch to keep all scenery fixed.
        patch_box = 683, 403, 798, 483
        flash = rgb_image(self.firing,(W,H))
        flash = np.asarray(flash.crop(patch_box)).astype(np.float32)
        clean = np.asarray(rgb_image(self.master,(W,H)).crop(patch_box)).astype(np.float32)
        yy, xx = np.mgrid[patch_box[1]:patch_box[3],patch_box[0]:patch_box[2]]
        mask = np.clip(1-((xx-743)/55)**2-((yy-444)/32)**2,0,1)**1.6
        return np.clip(flash-clean,0,255)*mask[...,None], (758-patch_box[0],447-patch_box[1])

    def warp(self,n):
        t = n*TAU/COUNT
        step = triangle(n,((0,0),(32,.08),(69,.68),(100,.39),(126,.06),
                            (163,1.),(197,.61),(231,.17),(266,.52),(288,0)))
        pale = beat(n,43,129) - .17*beat(n,12,41) + .81*beat(n,156,266)
        beast = beat(n,74,144) + beat(n,161,234)
        gape = .48*beat(n,60,115) + beat(n,158,212) + .46*beat(n,215,268)
        smiler = .50*beat(n,14,124) + beat(n,140,256)
        duck_back = .70*beat(n,102,144) + beat(n,232,275)
        breath = 1.0*math.sin(4*t)
        bx = -1.0*math.sin(2*t) + .7*duck_back
        by = .6*math.sin(3*t) + 5.*duck_back
        moves = {
            "siren": (-3.5*step,1.7*step,.020*step,.005*step,.007*step),
            "siren_arm": (-5.4*step,3.2*step,.041*step),
            "siren_other_arm": (4.2*step,.4*step,-.044*step),
            "pale": (6.2*pale,-8.0*pale,-.039*pale,.008*pale,.020*pale),
            "pale_head": (2.8*pale,-4.0*pale,.025*pale),
            "pale_elbow": (3.1*pale,2.0*pale,.046*pale),
            "beast": (-8.0*beast,1.8*beast,-.015*beast,.019*beast,.010*beast),
            "beast_jaw": (.5*beast,4.5*gape,-.105*gape,0,.083*gape),
            "beast_claw": (-3.7*beast,2.8*beast,-.046*beast),
            "smiler": (-4.0*smiler,2.4*smiler,.042*smiler,.016*smiler,.013*smiler),
            "smiler_lower": (1.6*smiler,-.7*smiler,0,.046*smiler,.070*smiler),
            "left_runner": (2.4*math.sin(6*t),2.7*math.sin(6*t+.4),.032*math.sin(6*t)),
            "right_runner": (-2.8*math.sin(4*t),2.3*math.sin(4*t),.044*math.sin(4*t)),
            "mid_left": (1.5*math.sin(7*t),1.3*math.sin(7*t),.036*math.sin(7*t)),
            "mid_right": (-1.9*math.sin(6*t),1.8*math.sin(6*t),.034*math.sin(6*t)),
            "mid_back": (1.2*math.sin(5*t),1.5*math.sin(5*t),.027*math.sin(5*t)),
            "distant": (1.8*math.sin(3*t),1.0*math.sin(5*t),.007*math.sin(2*t)),
            "sas_breath": (bx,by+.5*breath,.008*duck_back),
            "ground": (1.1*math.sin(3*t),.4*math.sin(4*t),.0025*math.sin(5*t)),
        }
        # Subtle push toward the middle as the gate opens in the visual.
        camera = (1.002 + .006*(1-math.cos(t))*.5, 650+3*math.sin(t), 321+1.8*math.sin(2*t))
        zoom, cx, cy = camera
        x = self.x/zoom + cx*self.sx*(1-1/zoom)
        y = self.y/zoom + cy*self.sy*(1-1/zoom)
        for name, values in moves.items():
            self.parts[name].apply(x,y,*values)
        out = cv2.remap(self.paint, x, y, cv2.INTER_CUBIC, borderMode=cv2.BORDER_REFLECT_101)
        # Changes are measured in original painting coordinates, independent of zoom.
        return out, camera, moves

    def light(self, image, n):
        t = n*TAU/COUNT
        # Vary the existing warm haze and the single red beacon in place.
        p = np.roll(self.fog,(round(2*math.sin(2*t)),round(14*math.sin(t))),axis=(0,1))
        p = cv2.resize(p,self.size,interpolation=cv2.INTER_LINEAR)
        d = (p-.62)*(5.8 + 2.8*math.sin(t))*self.vanishing
        red = (.7*math.sin(8*t)+.3*math.sin(5*t)) * 15*self.lamp
        out = image.astype(np.float32)
        out += d[...,None]*np.array((1.6, .83, .31),dtype=np.float32)
        out[...,0] += red
        out[...,1] += red*.23
        return Image.fromarray(np.rint(np.clip(out,0,255)).astype(np.uint8)).convert("RGBA")

    def flash(self, target, muzzle, effect, n):
        x,y = muzzle
        m,pin = self.muzzle_mask
        scaled = cv2.resize(m,None,fx=self.sx,fy=self.sy,interpolation=cv2.INTER_LINEAR)
        left,top = round((x-pin[0])*self.sx), round((y-pin[1])*self.sy)
        right,bottom = left+scaled.shape[1], top+scaled.shape[0]
        region = (max(0,left),max(0,top),min(self.w,right),min(self.h,bottom))
        if region[2]>region[0] and region[3]>region[1]:
            tint = scaled[region[1]-top:region[3]-top,region[0]-left:region[2]-left]*.85
            pix = np.array(target.crop(region))
            pix[:,:,:3] = np.minimum(255,pix[:,:,:3]+tint).astype(np.uint8)
            target.paste(Image.fromarray(pix),region[:2])
        # Fine sparks are visible for the shot frame only.
        d = ImageDraw.Draw(effect)
        for i in range(7):
            sx = x - 7 - ((i*19+n*5)%31)
            sy = y + ((i*17+n)%17 - 8)*.94
            d.line((sx*self.sx,sy*self.sy,(sx-1.2)*self.sx,(sy+.4)*self.sy),fill=(255,185,95,120+i*12),width=1)

    def tracer(self,layer,origin,direction,age,n):
        # A detached core advances through three separate positions, with a short
        # fading tail. The artwork is silent and never drives any game logic.
        off = (7.,70.,159.,254.)[age]
        span = (27.,58.,54.,39.)[age]
        dx,dy = direction
        point = lambda q: (origin[0]+dx*q,origin[1]+dy*q)
        tail,head = point(off),point(off+span)
        (ax,ay),(bx,by) = tuple((x*self.sx,y*self.sy) for x,y in (tail,head))
        d = ImageDraw.Draw(layer)
        d.line((ax,ay,bx,by),fill=(235,132,51,71-13*age),width=max(2,round(3.5*self.sx)))
        for i in range(1,9):
            m = (i-1)/8.
            p = i/8.
            d.line((ax+(bx-ax)*m,ay+(by-ay)*m,ax+(bx-ax)*p,ay+(by-ay)*p),
                   fill=(255,220 if n%3 else 228,161,round((60+180*p)*(1-.14*age))),
                   width=max(1,round(1.2*self.sx)))
        d.ellipse((bx-1.3,by-1.3,bx+1.3,by+1.3),fill=(255,248,213,239-age*28))
        return tail,head

    def sparks(self,n,target):
        layer = Image.new("RGBA",self.size)
        d = ImageDraw.Draw(layer)
        for i in range(27):
            cycle = (n*1.85+i*27.711)%126/126.
            if cycle >= .47:
                continue
            p = cycle/.47
            x = (1120-(14+(i*13)%48)*p)*self.sx
            y = (96-9*math.sin(i*.85)+7*p+(25+(i*11)%33)*p*p)*self.sy
            a = round(99*(1-p)*min(1,p*12))
            d.line((x,y,x-2.8*p*self.sx,y+3.2*p*self.sy),fill=(246,132,65,a),width=1)
        target.alpha_composite(layer)

    def frame(self,n):
        painting,camera,moves = self.warp(n)
        horn,lead = self.figures_pose(n)
        self.composite_figure(painting,self.horn,(750,143),horn,camera)
        self.composite_figure(painting,self.lead,(508,570),lead,camera)
        transform = self.guard_transform(n,camera)
        painting = self.paint_guard(painting,transform)
        image = self.light(painting,n)
        self.sparks(n,image)
        events = []
        age = stepped_age(n,"gign")
        if age <= 3:
            release = (n-age)%COUNT
            origin,direction = self.shot_origin(self.guard_transform(release,camera))
            shot = Image.new("RGBA",self.size)
            if age == 0:
                self.flash(image,origin,shot,n)
            tail,head = self.tracer(shot,origin,direction,age,n)
            image.alpha_composite(shot)
            events.append({"actor":"gign","age":age,"muzzle":origin,"tail":tail,"head":head})
        return image.convert("RGB"), {
            "frame":n,"movement":{k:[round(t,3) for t in v] for k,v in moves.items()},
            "tracers":events,"camera":camera,"frontGuard":self.guard_pose(n),"sirenHorn":horn,"leadInfected":lead,
        }

def digest(p):
    with p.open("rb") as f:
        return file_digest(f,"sha256").hexdigest()


def frame_range(arg):
    selected = set()
    for item in arg.split(","):
        first,_,last=item.partition("-")
        selected.update(range(int(first),int(last or first)+1))
    if not selected or min(selected) < 0 or max(selected) >= COUNT:
        raise ValueError("Frame must be between 0 and 287.")
    return sorted(selected)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--master",required=True,type=Path)
    p.add_argument("--firing",required=True,type=Path)
    p.add_argument("--clean",required=True,type=Path)
    p.add_argument("--output",required=True,type=Path)
    p.add_argument("--width",default=1440,type=int)
    p.add_argument("--frames",type=frame_range,default=list(range(COUNT)))
    args = p.parse_args()
    if not 640 <= args.width <= 1920 or args.width % 16:
        p.error("Width must be a multiple of 16 from 640 to 1920.")
    width,height = args.width,args.width*9//16
    cv2.setNumThreads(3)
    film = Poster(args.master,args.firing,args.clean,width,height)
    args.output.mkdir(parents=True,exist_ok=True)
    frames=[]
    for n in args.frames:
        still,measurement = film.frame(n)
        still.save(args.output / f"frame-{n:04d}.png",compress_level=3)
        frames.append(measurement)
        if n%12 == 0 or len(args.frames) < 50:
            print(f"{n:03d} | {len(measurement['tracers'])} tracers",flush=True)
    sources=[args.master,args.firing,args.clean]
    manifest=dict(canvas=[width,height],rate=FPS,nominalFrames=COUNT,poster=POSTER,
                  inputs={p.name:digest(p) for p in sources},frames=frames)
    (args.output/"composition.json").write_text(json.dumps(manifest,indent=2)+"\n",encoding="utf-8")


if __name__ == "__main__":
    main()
