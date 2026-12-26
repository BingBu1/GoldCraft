"""Ink and paint for the tracked cat. All source coordinates refer to the 1440 x 810 art board."""
from math import pi,sin,cos,tau
import cv2 as cv
import numpy as np
import skia as sk

sample=sk.SamplingOptions(sk.FilterMode.kLinear)
def read(art,name):
    return cv.resize(cv.imdecode(np.fromfile(art/(name+'.png'),np.uint8),1),(1440,810),interpolation=cv.INTER_AREA)

def clip(a):return np.clip(a,0,1)
def smooth(a):
    a=clip(a)
    return a*a*(3-2*a)
def outline(shape,points):
    return cv.fillPoly(np.zeros(shape[:2],np.uint8),[np.int32(points)],255,lineType=cv.LINE_AA)
def rgba(image,alpha):
    return np.dstack((image,np.uint8(clip(alpha)*255)))
def surface(img):
    return sk.Image.fromarray(cv.cvtColor(img,cv.COLOR_RGBA2mRGBA),colorType=sk.ColorType.kBGRA_8888_ColorType,alphaType=sk.AlphaType.kPremul_AlphaType)
def alpha(value):return sk.Paint(Alphaf=float(clip(value)),AntiAlias=True)
def blit(c,im,x,y,a=1):
    c.drawImage(im,x,y,sample,alpha(a))
def catmask(im):
    # Retain ink fringes, whiskers, and red beads. Close small holes in irises.
    g=im[:,:,1].astype(np.float32)
    m=clip((166-g)/66)
    return np.maximum(m,cv.morphologyEx(m,cv.MORPH_CLOSE,np.ones((11,11),np.uint8)))
def curve(t,keys):
    """Cubic interpolation along the continuous joint chain."""
    s=np.array(keys,np.float32)
    u=np.clip(t,0,len(s)-1)
    a=np.minimum(u.astype(int),len(s)-2)
    q=(u-a).astype(np.float32)
    l=s[np.maximum(a-1,0)]
    m=s[a]
    n=s[a+1]
    r=s[np.minimum(a+2,len(s)-1)]
    return m+.5*q*(n-l+q*(2*l-5*m+4*n-r+q*(3*(m-n)+r-l)))
def ribbon(c,texture,points,widths):
    # Tessellate the inking strip in its local tangent frame. Preserve arc
    # length as the articulated tail turns past the hock.
    t=np.linspace(0,len(points)-1,64,dtype=np.float32)
    x=curve(t,[p[0] for p in points])
    y=curve(t,[p[1] for p in points])
    nx,ny=np.gradient(y),-np.gradient(x)
    a=curve(t,widths)/np.hypot(nx,ny)
    left=np.column_stack((x-nx*a,y-ny*a))
    right=np.column_stack((x+nx*a,y+ny*a))
    vertices=np.stack((left,right),axis=1).reshape(-1,2).tolist()
    uv=[(x,float(y)) for y in np.linspace(0,texture.height()-1,len(t)) for x in (0,texture.width()-1)]
    mesh=sk.Vertices.MakeCopy(sk.Vertices.kTriangleStrip_VertexMode,[sk.Point(*p) for p in vertices],[sk.Point(*p) for p in uv])
    c.drawVertices(mesh,sk.Paint(Shader=texture.makeShader(sk.TileMode.kClamp,sk.TileMode.kClamp,sample)))

def tail_strip(im):
    # Sample the painted highlights and tapered silhouette in arc coordinates.
    points=[(747,315),(716,397),(677,485),(623,547),(561,582),(498,594),(449,608),(411,638),(400,677),(399,712)]
    t=np.linspace(0,9,500,dtype=np.float32)
    x=curve(t,[p[0] for p in points])
    y=curve(t,[p[1] for p in points])
    dx,dy=np.gradient(x),np.gradient(y)
    u=np.linspace(-1.18,1.18,112,dtype=np.float32)[None,:]
    w=curve(t,[45,38,38,35,32,30,30,30,28,26])
    p=u*(w/np.hypot(dx,dy))[:,None]
    art=cv.remap(im,x[:,None]+dy[:,None]*p,y[:,None]-dx[:,None]*p,cv.INTER_LINEAR)
    a=smooth((1.075-np.abs(u))*19)*catmask(art)
    a*=smooth(t[:,None]*1.26)*smooth((128-art[:,:,1].astype(np.float32))/43)
    a*=smooth((.92-u*u)*17)
    a*=smooth((.63+smooth((t[:,None]-3.4)/1.2)*.4-u*u)*14)
    a*=smooth((1.02-u*u-np.maximum(0,(t[:,None]-8.18)/.86)**2)*10)
    return surface(rgba(art,a))


# Independent head drawings, from the nape to the far eye. Register the
# skull at the ear roots, not at the tip of the rotating ear or the muzzle.
# Each entry is (sheet, panel, skull x, eye line, scale) in 256-unit boxes.
TURN = [
    ('01',0,135,129,1.10), ('01',1,134,129,1.10),
    ('01',2,130,129,1.10), ('01',3,129,129,1.10),
    ('01',4,127,129,1.10), ('01',5,125,129,1.10),
    ('12',3,120,123,1.09), ('12',4,120,123,1.09),
    ('12',5,120,123,1.09), ('12',6,120,123,1.09),
    ('12',7,120,123,1.09), ('23',0,123,118,1.10),
    ('23',2,123,118,1.10), ('23',3,124,118,1.10),
    ('23',4,124,118,1.10), ('23',5,124,118,1.10),
    ('34',0,125,117,1.10), ('34',1,125,117,1.10),
    ('34',2,126,117,1.10), ('34',3,127,117,1.10),
    ('blink',0,128,116,1.10),
]


def cut_sheet(art, sheet):
    name = 'eyelid' if sheet == 'blink' else 'head' + sheet
    image = cv.imdecode(np.fromfile(art / (name + '.png'), np.uint8), 1)
    h, w = image.shape[:2]
    return [cv.resize(image[y*h//2:(y+1)*h//2, x*w//4:(x+1)*w//4],
                      (320, 320), interpolation=cv.INTER_AREA)
            for y in range(2) for x in range(4)]


def register(cell, cx, cy, size):
    # Recover antialiased hair and whiskers from the pink paper. Flood the
    # connected paper only, leaving the light eyes and wet highlights intact.
    g = cell[:, :, 1].astype(np.float32)
    ink = np.uint8(g < 145)
    cv.floodFill(ink, None, (0, 0), 2)
    a = np.where(ink == 2, clip((196-g)/135), 1.).astype(np.float32)
    a[:3] = a[-3:] = a[:, :3] = a[:, -3:] = 0
    a *= smooth((np.minimum(np.arange(320), np.arange(319,-1,-1)) - 2) / 12)
    rgb = cell.astype(np.float32)
    # Normalize differences between the four painted sheets, with no mixing
    # between exposures. Preserve the different hues of the two irises.
    base = np.median(rgb[118:196, 111:164], axis=(0, 1))
    rgb += (np.float32([57, 41, 48])-base) * smooth((108-g)/43)[:, :, None]
    rgb = rgb - (1-a[:, :, None]) * [137, 161, 200]
    image = surface(rgba(np.uint8(np.clip(rgb, 0, 255)), a))
    return image, cx*1.25, cy*1.25, size*.8


def ink(color, width=0):
    brush = sk.Paint(AntiAlias=True, Color=color)
    if width:
        brush.setStyle(sk.Paint.kStroke_Style)
        brush.setStrokeWidth(width)
        brush.setStrokeCap(sk.Paint.kRound_Cap)
    return brush


def wash(a, b, colors, stops=None):
    return sk.Paint(AntiAlias=True, Shader=sk.GradientShader.MakeLinear(
        [sk.Point(*a), sk.Point(*b)], colors, stops))


def stroke(c, path, color, width):
    c.drawPath(path, ink(color, width))


def oval(c, x, y, w, h, color):
    c.drawOval(sk.Rect.MakeXYWH(x-w, y-h, 2*w, 2*h), ink(color))


class Heads:
    def __init__(self, art):
        sheets = {k: cut_sheet(art, k) for k in ('01', '12', '23', '34', 'blink')}
        self.cels = [register(sheets[k][i], x, y, z) for k, i, x, y, z in TURN]
        self.blink = [register(cell, 128, 116, 1.10) for cell in sheets['blink']]

    def paint(self, c, pose, t):
        a = pose['look']
        index = round(a*(len(TURN)-1))
        cel = self.cels[index]
        if index == len(TURN)-1:
            cel = self.blink[round(7*pose['blink'])]
        img, x, y, size = cel
        hx, hy = pose['head']
        hx += 9*a
        hy -= 18*a + 7
        sx, sy = pose['shoulder']
        # The neck extends before the chin lifts. Its outline is re-inked
        # into the shoulder at the current pose, behind the moving jaw.
        neck = sk.Path().moveTo(sx-86, sy-28)
        neck.cubicTo(sx-34, sy-111, hx-85, hy+76, hx-70, hy-8)
        neck.lineTo(hx+66, hy+16)
        neck.cubicTo(hx+52, hy+77, sx+103, sy-121, sx+74, sy+16)
        neck.close()
        c.drawPath(neck, wash((sx-35,sy-50),(sx+111,sy-20),
                              [0xff312636,0xff292435,0xff36293c]))
        stroke(c,neck,0x46211a2c,1.5)
        c.save()
        c.translate(hx, hy)
        c.rotate(1.4*sin(t*3) + 6.2*sin(pi*a) - 5.8*a*sin(4*t+1))
        c.scale(size*1.055,size*1.055)
        blit(c,img,-x,-y)
        c.restore()


def toe_pads(c, x, y, roll, front):
    # The palm pivots beneath the hock, visible only after the paw peels
    # off the floor. Shorten its projected height as it faces the ground.
    if roll < .12 or front:
        return
    c.save()
    c.translate(x, y-3)
    s = .78 if front else 1
    c.scale(s*(.85+.15*roll), s*roll)
    for u,v,w,h in [(0,-51,15,12),(-11,-55,8,8),(11,-55,8,8),
                    (-21,-29,7,10),(-7,-17,7,10),(8,-17,7,10),(21,-29,7,10)]:
        oval(c,u,v,w+1.4,h+1.6,0xff1c1524)
        oval(c,u,v,w,h,0xff74364b)
        oval(c,u-1.5,v-2,w*.73,h*.67,0xff823e52)
        oval(c,u-3,v-4,1.4,1.6,0xffac5d68)
    c.restore()

def leg_cel(c, leg, front, far):
    """Ink the outline in a single pen path from upper limb to toes and back."""
    (x,y),(kx,ky),(ax,ay),(px,py),q,pad,lift = leg
    # Track a rolling hock, the wrist folds in the opposite direction.
    # During swing displace the wrist before the toes, then uncurl at contact.
    r = 29 if front else 35
    r -= (2 if far else 0) + 3*lift
    ax = .62*ax + .38*px + (13 if front else -7)*lift
    ay = min(py-55, ay - (8 if front else 14))
    kx = kx*.50 + x*.50
    ky = min(max(ky,y+55),ay-42)
    if front:
        # Leave room for the slanted forearm between elbow and wrist.
        # The wrist never kinks inwards beneath the weight-bearing leg.
        ky = min(ky, ay-83)
        kx = .56*kx + .44*(x*.45 + px*.55) + .14*(px-x)
        ax = .76*px + .24*kx - 9 + 6*lift
    else:
        ky = min(ky, ay-91)
        ax = .49*ax + .35*px + .16*kx - 7*lift
    side = 1 if front else -1
    w = 23 if front else 29
    thick = 46 if front else 61
    knee = 37 if front else 51
    # Toe splay during weight acceptance and the distinctive sickle of
    # the long rear heel have different arcs even when the foot is planted.
    r += 2*max(0, 1-q*8)
    tip = px + (10 if front else 7)*(1-pad)
    height = 23 + 12*pad + 3*lift
    p = sk.Path().moveTo(x-thick*.52, y-24)
    p.cubicTo(x-thick-1,y+33,kx-knee,ky-46,kx-knee,ky)
    p.cubicTo(kx-knee,ky+30,ax-w+side*2,ay-32,ax-w,ay)
    p.cubicTo(ax-w-1,ay+17,px-r+1,py-height-12,px-r,py-height)
    p.cubicTo(px-r,py-7,tip-r*.75,py,tip-10,py)
    p.quadTo(tip,py+1,tip+11,py)
    p.cubicTo(tip+r*.94,py,tip+r+3,py-11,tip+r,py-height)
    p.cubicTo(tip+r-4,py-height-13,ax+w,ay+15,ax+w,ay)
    p.cubicTo(ax+w,ay-31,kx+knee,ky+27,kx+knee,ky)
    p.cubicTo(kx+knee+4,ky-39,x+thick+9,y+36,x+thick*.44,y-26)
    p.close()
    # Rim light follows the outside of the joint, independent of fur colour.
    c.drawPath(p,wash((x,y-5),(px,py),[0xff2d2538,0xff382c3e,0xff433343,0xff392b39]))
    c.save()
    c.clipPath(p, True)
    rim=sk.Path().moveTo(x+thick-3,y-19)
    rim.cubicTo(x+thick, y+28, kx+knee-6,ky-39,kx+knee-5,ky)
    rim.cubicTo(kx+knee-5,ky+25,ax+w-5,ay-25,ax+w-5,ay)
    rim.quadTo(ax+w-3,ay+22,tip+r-4,py-16)
    stroke(c,rim,0x2963495f,29)
    stroke(c,rim,0x29836484,10)
    stroke(c,rim,0x33543554,3)
    shade=sk.Path().moveTo(x-thick*.55,y)
    shade.cubicTo(kx-knee*.7,ky+20,ax-w*.82,ay-31,px-r*.53,py)
    stroke(c,shade,0x2620152e,29)
    stroke(c,shade,0x17201a2c,18)
    for i in range(8):
        u = (i*17 % 23) - 10
        fur = sk.Path().moveTo(kx+u,ky-6+i*3)
        fur.quadTo(kx+u+13,ky-15, kx+u+25,ky-26+i*2)
        stroke(c,fur,0x196e516b,.85)
    for u in (-10,8):
        crease=sk.Path().moveTo(tip+u,py)
        crease.quadTo(tip+u-3,py-8,tip+u-1,py-14)
        stroke(c,crease,0x9a1d1826,1.2)
    if pad > .1 and not front:
        oval(c,px,py-46*pad,r-1,45*pad,(round(130*pad)<<24)|0x211628)
    toe_pads(c,px,py,pad,front)
    if far:
        c.drawPaint(ink(0x62160e1a))
    # Fine static ink grain in the local coordinate frame of each paw.
    for i in range(36):
        offset = (i*23 % 47) - 21
        u = ((i*31)%37)/37
        v = u*u*(3-2*u)
        fx = ax*(1-v)+px*v+offset
        fy = ay*(1-u)+(py-height)*u
        c.drawLine(fx,fy,fx+1+(px-ax)*.05,fy+3+i%7,ink(0x146e536a,.8))
    c.restore()
    stroke(c,p,0xbb201728,1.55)
    # A few broken wet contour lines, curved in the direction of the fur.
    for u in (0,1,2):
        strand=sk.Path().moveTo(ax+w-2,ay-12+u*9)
        strand.quadTo(ax+w+1,ay+1+u*9,ax+w+2+u*1.7,ay+9+u*10)
        stroke(c,strand,0x9d362331,1.)
    if not far:
        oval(c,kx+knee-14,ky-32,2.3,5.6,0xff9b223e)
        oval(c,kx+knee-14.4,ky-34,1.1,1.8,0xfff2a1aa)


class Kitten:
    def __init__(self,art):
        im=read(art,'alley')
        self.head=Heads(art)
        self.tail=tail_strip(im)
        # Preserve the approved painting on the back. Redraw the moving
        # limbs below it instead of stretching a strip of photographed leg.
        y,x=np.indices(im.shape[:2],np.float32)
        a=catmask(im)*smooth((165-im[:,:,1].astype(np.float32))/52)
        a*=outline(a.shape,[(607,226),(793,187),(853,196),(894,221),
            (966,260),(1016,298),(1022,380),(999,439),(951,471),
            (886,485),(824,483),(726,489),(660,450),(620,394)])/255
        a*=smooth((492-y-.0021*(x-816)**2)/47)
        a*=smooth((x-640)/38 + (400-y)/58)
        erase = smooth((x-643)/37)*smooth((777-x)/42)*smooth((y-293)/76)*smooth((468-y)/26)
        im=np.uint8(im*(1-erase[:,:,None])+np.roll(im,-89,axis=1)*erase[:,:,None])
        a*=smooth((x-619)/22)*smooth((y-189)/17)
        a*=1-smooth((x-922)/44)
        a*=1-smooth((x-853)/49)*smooth((321-y)/73)
        self.body=surface(rgba(im[178:510,609:1040],a[178:510,609:1040]))

    def paint(self,pose,t):
        surf=sk.Surface(1440,810)
        c=surf.getCanvas()
        c.clear(0)
        feet=pose['legs']
        bx,by=pose['back']
        sx,sy=pose['shoulder']
        self.head.paint(c,pose,t)
        # Underpainting follows both scapula and pelvis through the
        # change of perspective. Keep the shoulder opaque behind the fur.
        flank=sk.Path().moveTo(bx-81,by-66)
        flank.cubicTo(bx+13,by-199,sx-47,sy-101,sx+28,sy-98)
        flank.cubicTo(sx+103,sy-42,sx+61,sy+47,sx+28,sy+91)
        flank.quadTo(sx-36,sy+175,bx-43,by+79)
        flank.close()
        c.drawPath(flank,wash((sx-69,sy-117),(sx+59,sy+122),
                              [0xff35283b,0xff302539,0xff362b3a]))
        stroke(c,flank,0x3c291e30,1.35)
        shoulder = sk.Path().moveTo(sx-60, sy-49)
        shoulder.cubicTo(sx-27, sy-70, sx+28, sy-100, sx+57, sy-78)
        shoulder.cubicTo(sx+92, sy-55, sx+86, sy+52, sx+30, sy+94)
        shoulder.lineTo(sx-44,sy+97)
        shoulder.close()
        c.drawPath(shoulder,wash((sx+9,sy),(sx+89,sy),
                                  [0xff302738,0xff392a3d,0xff533747]))
        stroke(c,shoulder,0x41201427,1.4)
        for i in (2,3,0,1):
            leg_cel(c,feet[i],i>=2,i%2==0)
        c.save()
        c.translate(bx,by)
        c.rotate((sy-335-by+364)*.125)
        c.scale(1+(sx-905-bx+762)*.002,1)
        blit(c,self.body,609-762,178-364)
        c.restore()
        ribbon(c,self.tail,pose['tail'],[49,42,40,38,35,34,33,31,29,28])
        return surf.makeImageSnapshot()
