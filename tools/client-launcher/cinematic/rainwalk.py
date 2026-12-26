"""Render the eight second tracking shot using the Blender exposure sheet and ink cels."""
import argparse
import json
from math import cos,sin,tau,pi
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import random
import cv2 as cv
import numpy as np
import skia as sk
from kitten import read,outline,rgba,surface,clip,smooth,blit,sample,Kitten

W,H,FPS,N=1440,810,60,480
cv.setNumThreads(1)

def tint(rgb,amount):
    return sk.Paint(Color=(int(max(0,min(255,amount)))<<24)|rgb,AntiAlias=True)
def boot(plate,side):
    if side==0:
        points=[(133,0),(149,95),(110,152),(95,193),(118,172),(114,276),(139,227),(152,256),(116,301),(98,312),(91,380),(64,429),(83,491),(100,504),(78,578),(99,624),(154,634),(237,630),(259,566),(244,477),(248,380),(283,424),(264,333),(273,307),(309,270),(315,341),(343,255),(350,154),(392,77),(394,0)]
        rect=(43,400,636)
    else:
        points=[(1230,0),(1236,126),(1252,33),(1270,123),(1226,302),(1262,269),(1234,397),(1261,361),(1288,370),(1260,441),(1247,491),(1200,539),(1203,570),(1274,576),(1384,577),(1394,496),(1397,471),(1374,409),(1388,393),(1417,339),(1437,407),(1440,408),(1440,0)]
        rect=(1184,1440,581)
    x,x2,h=rect
    a=outline(plate.shape,points)[:h,x:x2]/255
    src=plate[:h,x:x2]
    a*=smooth((180-src[:,:,1].astype(np.float32))/65)
    layer=rgba(src,a)
    return surface(cv.copyMakeBorder(layer,180,0,0,0,cv.BORDER_REFLECT)),x,h

def shoe_phase(n,side):return (n/N*(3 if side else 3)+(.59 if side else .12))%1

def ripple(c,x,y,r,fade):
    if r<2 or not fade:return
    for color,opacity,dy,w in [(0x711526,126,1,2.2),(0xffdddc,188,0,1.1)]:
        a=tint(color,opacity*fade)
        a.setStyle(sk.Paint.kStroke_Style)
        a.setStrokeWidth(w)
        c.drawOval(sk.Rect.MakeXYWH(x-r,y-.129*r+dy,2*r,.258*r),a)

def splash(c,x,y,q,amount,seed):
    if q>=1 or q<0:return
    a=1-q
    rng=random.Random(seed)
    for j in range(int(11*amount)):
        side=1 if j%2 else -1
        width=rng.uniform(18,66)
        high=rng.uniform(8,52)
        z=4*q*a
        px=x+side*(20+width*q)*amount
        py=y+(rng.uniform(-6,6)-high*z)*amount
        rr=rng.uniform(.5,1.7)*amount
        c.drawCircle(px,py,rr,tint(0x9c3345,a*168))
        c.drawCircle(px-.45,py-1,rr*.71,tint(0xffeded,a*255))
        if q<.34:
            c.drawLine(px,py,px-side*q*width*amount*.64,y,tint(0xffcecd,a*147))

class Rainwalk:
    def __init__(self,root):
        self.root=root
        self.poses=json.loads((root/'poses.json').read_bytes())
        assert len(self.poses)==N
        self.contacts=np.zeros((N,4))
        for limb in range(4):
            age=100
            for n in range(-N,N):
                q=self.poses[n]['legs'][limb][4]
                age=0 if q<self.poses[(n-1)%N]['legs'][limb][4] else age+1
                if n>=0:self.contacts[n,limb]=age/FPS
        art=root.parent/'art'
        self.kitten=Kitten(art)
        self.paint_water=self.water(art)
        self.road=read(art,'cleanstreet')
        self.base=surface(cv.cvtColor(self.road,cv.COLOR_BGR2BGRA))
        plate=read(art,'alleyplate')
        self.boots=[boot(plate,i) for i in range(2)]
        # Repeat a feathered water exposure in perspective as the camera travels.
        y,x=np.indices((550,W),np.float32)
        self.depth=y/550
        self.wx=x
        self.wy=y+260
        self.foam=smooth((y-3)/108)
        rng=random.Random(681)
        self.rain=[(rng.randrange(W+128),rng.random(),rng.randrange(10,26),rng.uniform(13,86),rng.random()) for _ in range(540)]
        self.pools=[(rng.randrange(W),rng.randint(353,821),rng.random(),rng.randint(6,14),rng.uniform(.5,1.4)) for _ in range(110)]
    def water(self,art):
        # At the pause preserve the painted reflections and the narrow red
        # ripples immediately around the pads. Feather into the moving lane.
        im=read(art,'alley')
        y,x=np.indices(im.shape[:2],np.float32)
        a=np.zeros_like(x)
        for u,v,rx,ry in [(673,743,184,31),(789,684,125,21),(930,618,162,24)]:
            waves=smooth(2.5*(1-((x-u)/rx)**2-((y-v)/ry)**2))
            mirror=smooth((y-v)/12)*smooth((77-abs(x-u))/46)
            a=np.maximum(a,np.maximum(waves,mirror))
        # Keep the moving feet out of the reflection plate.
        a*=1-self.kitten.area
        return surface(rgba(im[585:,459:1111],a[585:,459:1111]))
    def street(self,c,n,k,t):
        blit(c,self.base,0,0)
        # Distant crowd drifts more slowly than near boots.
        for j in range(15):
            x=20+j*98
            c.save()
            c.clipRect(sk.Rect.MakeXYWH(x,55,98,238))
            blit(c,self.base,2.2*sin(t*(3+j%3)+j),3.7*cos(t*6+j*2))
            c.restore()
        for offset in (0,.5):
            p=(k+offset)%1-.5
            fade=sin(pi*(p+.5))**2
            if fade<.001:continue
            amount=self.depth*p
            x=self.wx-amount*(self.wx-800)*.06+amount*168
            y=self.wy-106*amount
            layer=cv.remap(self.road,x,y,cv.INTER_LINEAR,borderMode=cv.BORDER_REFLECT)
            blit(c,surface(rgba(layer,self.foam)),0,260,fade)
        for x,y,phase,freq,z in self.pools:
            q=(n/N*freq+phase)%1
            ripple(c,x-43*q,y+27*q,(5+39*q)*z,(1-q)*.43)
            if q<.11:c.drawLine(x,y-6,x-.6,y,tint(0x9f1730,136))
    def walker(self,c,n,side):
        pic,left,height=self.boots[side]
        q=shoe_phase(n,side)
        direction=1 if side else -1
        swing=max(0,(q-.56)/.44)
        lift=sin(pi*swing)**1.65
        p=q-float(smooth(swing))-.25
        cx=1310 if side else 169
        ground=height+86*p
        x=cx+direction*(136*p-20*lift)
        y=ground-(81 if side else 103)*lift
        scale=1.042+p*.27
        def draw():
            c.save()
            c.translate(x,y)
            c.rotate(direction*(9*lift+3*sin(q*tau)))
            c.scale(scale,scale)
            blit(c,pic,left-cx,-height-180)
            c.restore()
        c.save()
        c.translate(0,ground*2-10)
        c.scale(1,-1)
        c.saveLayerAlpha(None,137)
        draw()
        c.restore()
        c.restore()
        if q<.54:ripple(c,x,ground,100+248*q,(.54-q)*1.6)
        draw()
        for j in (-1,1):
            splash(c,x+j*78,ground,q*4.5,1.95,84+side+j)
    def weather(self,c,n,near):
        for x,y,freq,length,weight in self.rain:
            if (weight>.68)!=near:continue
            phase=(y+freq*n/N)%1
            py=phase*1000-99
            px=x-66-38*phase+4*sin(n*tau/N)
            bold=weight>.92
            pen=tint(0xa80c22 if weight>.48 else 0xffdbd9,(49+weight*55 if not bold else 81))
            pen.setStrokeWidth(1.6 if bold else .85)
            c.drawLine(px,py,px+length*.039,py-length,pen)
            if bold:
                c.drawLine(px-.7,py-5,px+.2,py-23,tint(0xff8a8c,98))
    def drops(self,c,pose,n):
        x,y=pose['back']
        hx,hy=pose['head']
        hx+=23*pose['look']
        x+=(762-x)*pose['look']
        y+=(364-y)*pose['look']
        for j,(u,v) in enumerate([(773,214),(819,213),(863,225),(730,230),(674,285),(875,242),(797,213),(921,251)]):
            q=(n*(6+j%4)/N+j*.417)%1
            u+=x-762
            v+=y-364
            if q<.27:
                splash(c,u,v,q/.27,.49,430+j)
            else:
                px=u+(j-3)*3*q+5*sin(j+q*2)
                py=v+q*q*(34+j*7)
                rr=2.1+1.1*q
                c.drawLine(px,py,px-.5,py-14*q,tint(0xb61932,160))
                c.drawCircle(px,py,rr,tint(0xb60627,201))
                c.drawCircle(px-.65,py-1.3,1.1,tint(0xffb6c0,231))
        q=(n*4/N+.12)%1
        if q<.61:
            px=hx+67
            py=hy+95+800*q*q
            c.drawLine(px,py,px,py-5-38*q,tint(0x9f0921,155))
            c.drawCircle(px,py,2.3,tint(0xc51e40,222))
    def frame(self,n):
        pose=self.poses[n]
        t=n*tau/N
        k=pose['cycle']
        surf=sk.Surface(W,H)
        c=surf.getCanvas()
        c.clear(0xff271920)
        dx,dy=11*sin(t)+2*sin(tau*k),3*sin(tau*k*2)
        zoom=1.024+.007*pose['look']-.005*cos(t)
        self.street(c,n,k,t)
        self.weather(c,n,False)
        for side in range(2):self.walker(c,n,side)
        c.save()
        c.translate(829,437)
        c.scale(.996,.996)
        c.translate(-829,-437)
        cat=self.kitten.paint(pose,t)
        for j,leg in enumerate(pose['legs']):
            (x,y),q,pad,lift=leg[3:]
            floor=y+lift*(59 if j<2 else 43)
            # Mirror the foot about the water plane, leaving an air gap
            # when it rises. Distort with horizontal capillary waves.
            c.save()
            c.clipRect(sk.Rect.MakeXYWH(x-52,floor,104,255))
            c.translate(0,floor*2)
            c.scale(1,-1)
            for delta in range(0,224,4):
                yy=floor-delta-4
                g=1-delta/224
                shift=(1.8+.045*delta)*sin(delta*1.1+t*13)
                src=sk.Rect.MakeXYWH(x-50,yy,100,4)
                dst=sk.Rect.MakeXYWH(x-50+shift,yy,100,4)
                c.drawImageRect(cat,src,dst,sample,tint(0xffffff,g*(133-62*lift)))
            c.restore()
            q=self.contacts[n,j]
            if q<.69:
                ripple(c,x,floor,35+q*158,(1-q/.69)*.89)
                ripple(c,x,floor,28+q*101,(1-q/.69)*.69)
            c.drawOval(sk.Rect.MakeXYWH(x-39,floor-4,78,10),tint(0x3a0e25,91*(1-lift)**5))
        rest=smooth((pose['look']-.78)/.19)*smooth(1-abs(k-2.724)/.04)
        if rest>0:
            blit(c,self.paint_water,459,585,rest)
        blit(c,cat,0,0)
        for j,leg in enumerate(pose['legs']):
            (x,y),q,pad,lift=leg[3:]
            phase=q
            q=self.contacts[n,j]
            if q<.26:
                splash(c,x,y,q/.26,.74 if j<2 else .61,831+j)
                if j<2 and y>=max(leg[3][1] for leg in pose['legs'][:2] if abs(leg[3][0]-x)<62):
                    ripple(c,x,y,29+q*190,1-q/.26)
            if .621<phase<.774 and lift>0:
                splash(c,x,y+lift*(63 if j<2 else 44),(phase-.621)/.153,.6,924+j)
        self.drops(c,pose,n)
        c.restore()
        self.weather(c,n,True)
        c.resetMatrix()
        image=np.array(surf.makeImageSnapshot())
        affine=np.float32([[zoom,0,720*(1-zoom)+dx],[0,zoom,405*(1-zoom)+dy]])
        return cv.cvtColor(cv.warpAffine(image,affine,(W,H),flags=cv.INTER_CUBIC),cv.COLOR_BGRA2BGR)
    def save(self,n):
        path=self.root/'exposures'/('frame-%04d.png'%n)
        cv.imencode('.png',self.frame(n),[cv.IMWRITE_PNG_COMPRESSION,1])[1].tofile(path)
        if n%20==0:print(n,flush=True)

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root',type=Path)
    parser.add_argument('--sample',type=int,nargs='+')
    parser.add_argument('--workers',type=int,default=4)
    args=parser.parse_args()
    film=Rainwalk(args.root)
    (args.root/'exposures').mkdir(exist_ok=True)
    with ThreadPoolExecutor(args.workers) as pool:
        list(pool.map(film.save,args.sample or range(N)))
