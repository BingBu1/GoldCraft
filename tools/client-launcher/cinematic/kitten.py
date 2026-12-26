"""Ink and paint for the tracked cat. All source coordinates refer to the 1440 x 810 art board."""
from math import acos,atan2,cos,degrees,pi,sin,tau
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
# Individually selected drawings in screen order. Coordinates below register
# each square to the 352 px crop of the original (819, 0). The ear crossing
# and reveal of the second iris need more exposures than the head-on hold.
TURN = (
    ('turn01', 0, 4.2, 4.3, 0.9666), ('bridge01', 0, -0.1, 12.9, 0.9612),
    ('bridge01', 1, -3.5, 13.7, 0.9734), ('bridge01', 2, -3.9, 11.8, 0.9805),
    ('bridge01', 3, -4.0, 12.7, 0.9805), ('bridge01', 4, 0.7, 13.7, 0.9645),
    ('bridge01', 5, 1.7, 13.8, 0.9602), ('bridgenape', 0, 3.3, 17.5, 0.9581),
    ('bridgenape', 2, 2.6, 17.4, 0.9578), ('bridgenape', 3, 2.8, 17.7, 0.9564),
    ('bridgenape', 4, 2.8, 18.0, 0.9546), ('bridge12', 0, -1.6, 10.1, 1.0018),
    ('bridge12', 2, -0.7, 9.8, 1.0032), ('bridge12', 3, 0.0, 9.2, 0.9950),
    ('bridge12', 4, -0.1, 8.2, 0.9996), ('bridge12', 5, 0.0, 7.3, 1.0036),
    ('bridgeprofile', 0, 3.7, 6.4, 0.9528), ('bridgeprofile', 2, 5.0, 7.4, 0.9480),
    ('bridgeprofile', 3, 5.4, 8.6, 0.9464), ('bridgeprofile', 4, 4.4, 11.7, 0.9511),
    ('bridge23', 0, 3.3, 1.6, 0.9444), ('bridge23', 1, 2.8, 2.0, 0.9458),
    ('bridge23', 2, -0.4, 4.2, 0.9619), ('bridge23', 3, 0.1, 6.4, 0.9627),
    ('bridge23', 4, -0.3, 8.7, 0.9612), ('bridge23', 5, -0.1, 9.5, 0.9737),
    ('turn23', 3, 1.6, 5.7, 0.9870), ('turn23', 4, 3.3, 6.5, 0.9853),
    ('turn34', 1, 1.2, 4.4, 0.9867), ('bridge34', 0, 1.6, 6.6, 0.9806),
    ('bridge34', 1, 2.2, 7.5, 0.9798), ('bridge34', 2, 3.4, 8.1, 0.9767),
    ('bridge34', 3, 5.1, 9.9, 0.9726), ('bridge34', 4, 6.4, 11.7, 0.9663),
    ('bridge34', 5, 7.5, 13.0, 0.9630), ('turn34', 5, 5.6, 12.9, 0.9704),
)


def turn_index(look):
    # Blender already eases the neck rotation. Distribute the actual
    # drawings more evenly through its fastest part, in both directions.
    exposure=.34*look+.66*acos(1-2*float(clip(look)))/pi
    return round((len(TURN)+1)*exposure)


def sheet(art, name, rows, cols):
    raw=cv.imdecode(np.fromfile(art/(name+'.png'),np.uint8),cv.IMREAD_COLOR)
    h,w=raw.shape[:2]
    if h%rows or w%cols:
        raise ValueError('Incomplete cel sheet: '+name)
    return [cell for row in np.vsplit(raw,rows) for cell in np.hsplit(row,cols)]


def ink(cell):
    """Lift ink from rose paper, retaining bright areas enclosed by the line."""
    g=cell[:,:,1].astype(np.float32)
    # A neighbouring panel can leave a dark corner pixel. Flood from
    # a clean outer margin shared by all four edges, never from the art.
    outside=np.pad(np.uint8(g>=112),1,constant_values=1)
    cv.floodFill(outside,None,(0,0),2)
    a=np.where(outside[1:-1,1:-1]==2,smooth((163-g)/74),1.).astype(np.float32)
    return a


def turn_cels(art):
    sheets={k:sheet(art,k,2,3) for k in sorted({r[0] for r in TURN})}
    y,x=np.indices((352,352),np.float32)
    for name,index,dx,dy,size in TURN:
        im=cv.resize(sheets[name][index],(352,352),interpolation=cv.INTER_AREA)
        a=ink(im)
        if not .36<a.mean()<.57:
            raise ValueError(f'Invalid head matte in {name} drawing {index}')
        # Keep the spiky outer strands and whiskers. Feather the painted
        # shoulder behind the original mantle, never into the jawline.
        g=im[:,:,1].astype(np.float32)
        lines=smooth((cv.GaussianBlur(g,(9,9),2)-g-3)/25)
        lines*=smooth((x-236)/36)*smooth((y-117)/34)*smooth((245-y)/46)
        a*=smooth((x-36)/24)*smooth((317-x)/26)
        a*=smooth((286-x)/14)+smooth((y-78)/40)*smooth((x-272)/14)
        a=np.maximum(a,lines)
        a*=smooth((x-25)/40)*smooth((348-x)/17)*smooth((y-4)/9)
        a*=smooth((299-y+.34*(x-160))/48)
        # Drawn at a different paper size, all anchored at the nape.
        length=round(352*size)
        pic=cv.resize(rgba(im,a),(length,length),interpolation=cv.INTER_AREA)
        yield surface(pic),819+dx,dy


def eyelids(master,art):
    # These eight painted eyelid drawings have a different cheek contour
    # from the key art. Register only the lids, leaving both cheek and nose.
    board=cv.imdecode(np.fromfile(art/'eyelid.png',np.uint8),cv.IMREAD_COLOR)
    h,w=board.shape[:2]
    for i in range(1,8):
        row,col=divmod(i,4)
        pic=board[row*h//2:(row+1)*h//2,col*w//4:(col+1)*w//4]
        im=cv.resize(pic,(352,352),interpolation=cv.INTER_CUBIC)
        crop=master[123:201,944:1094].copy()
        y,x=np.indices(crop.shape[:2],np.float32)
        x+=944
        y+=123
        for cx,cy,u,v,sx,sy,rx,ry,slope in [
                (988,164,184,159,1.14,1.,33,26,.12),
                (1073,155,276,151,1.,1.,18,24,.14)]:
            dx=x-cx
            dy=y-cy-slope*dx
            matte=smooth((1-(dx/rx)**2-(dy/ry)**2)*2.95)
            color=cv.remap(im,u+dx*sx,v+dy*sy,cv.INTER_CUBIC)
            # The far eyelid stops at the pink edge light on the brow.
            if cx>1000:
                matte*=smooth((1088-x)/3)
                color=np.minimum(color,np.where((x>1085)[:,:,None],112,255))
            crop=np.uint8(crop.astype(np.float32)*(1-matte[:,:,None])+color*matte[:,:,None])
        yield surface(rgba(crop,np.ones(crop.shape[:2],np.float32)))


def mask(image):
    # This board has pink paper and water. Keep hair, blood and the
    # full range of colours enclosed by the eye outlines.
    g=image[:,:,1].astype(np.float32)
    m=clip((180-g)/100)
    m=cv.morphologyEx(m,cv.MORPH_CLOSE,np.ones((3,3),np.uint8))
    for x,y in ((988,164),(1073,156)):
        if g[y,x]<170:
            m[y-14:y+15,x-12:x+12]=1
    return m


def crop(img,alpha,x,y,r,b):
    return surface(rgba(img[y:b,x:r],alpha[y:b,x:r])),x,y


def head(im,a):
    y,x=np.indices(a.shape,np.float32)
    alpha=a*smooth((x-870)/35)*smooth((362-y+.3*(x-975))/45)
    # Hold the spiky whisker lines against their original pink field.
    alpha=np.maximum(alpha,smooth((x-1077)/20)*smooth((1170-x)/38)*
                     smooth((y-130)/33)*smooth((269-y)/40))
    return crop(im,alpha,804,0,1194,366)

# Times are measured from contact. During swing, use a second strip to
# pass the wrist and roll the toes before loading the foot again.
FORE = (
    (0.,'front9',0),(.075,'front9',1),(.50,'front9',2),
    (.645,'front9',3),(.702,'front9',4),(.754,'front9',5),
    (.796,'reach9',0),(.832,'reach9',1),(.873,'reach9',2),
    (.911,'reach9',3),(.947,'reach9',4),(.979,'reach9',5),
)
HIND = (
    (0.,'hind9',5),(.104,'hind9',0),(.531,'hind9',1),
    (.624,'hind9',2),(.671,'hind9',3),(.706,'roll9',0),
    (.737,'swing9',0),(.759,'swing9',1),(.781,'swing9',2),
    (.805,'swing9',3),(.825,'swing9',4),(.843,'swing9',5),
    (.862,'extend9',0),(.884,'extend9',1),(.906,'extend9',2),
    (.928,'extend9',3),(.951,'extend9',4),(.979,'extend9',5),
)


def leg_strip(art,name):
    # Some ink extends beyond the nominal sixth of the sheet. Extract
    # connected silhouettes before cropping so no toes or hairs are cut.
    im=sheet(art,name,1,1)[0]
    count,ids,stats,_=cv.connectedComponentsWithStats(np.uint8(im[:,:,1]<128))
    order=sorted((i for i in range(1,count) if stats[i,4]>10000),
                 key=lambda i: stats[i,0])
    if len(order)!=6:
        raise ValueError('Expected six separate limbs: '+name)
    for i in order:
        x,y,w,h=stats[i,:4]
        xs=slice(x-4,x+w+4)
        ys=slice(y-4,y+h+4)
        frame=im[ys,xs]
        a=ink(frame)*cv.dilate(np.uint8(ids[ys,xs]==i),np.ones((5,5),np.uint8))
        yield frame,a


class LegCel:
    """A complete painted leg pinned to the support point, with a free shoulder."""
    def __init__(self,frame,mask,front):
        h,w=mask.shape
        s=.431 if front else .667
        def center(q):
            row=mask[round(q*h)]
            ends=np.flatnonzero(row>.55)
            return (ends[0]+ends[-1])/2
        # Measure the sole and upper axis on the ink instead of guessing the
        # length from its panel. All roll angles use the original toe contour.
        self.x=center(.965)
        self.y=h-4
        axis=.52 if front else .39
        self.lean=atan2(center(axis)-self.x,self.y-axis*h)
        self.edge=np.column_stack(np.where(mask>.54))[:,::-1].astype(np.float32)
        self.edge=cv.convexHull(self.edge).reshape(-1,2)-[self.x,self.y]
        fade=.22 if front else .36
        mask=mask*smooth((np.arange(h,dtype=np.float32)[:,None]/h-.045)/fade)
        self.planes=[]
        for far in (False,True):
            scale=s*(.96 if far else 1.)
            # Reduce to the final brush size offline; leave subpixel motion
            # and the rigid projected angle to the compositor.
            light=(.77 if far else .865) if front else (.862 if far else 1.)
            pixels=rgba(np.uint8(frame*light),mask)
            img=cv.resize(pixels,None,fx=scale,fy=scale,interpolation=cv.INTER_AREA)
            self.planes.append((surface(img),scale))

    def place(self,c,px,py,origin,far):
        u,v=origin
        angle=atan2(u-px,py-v)-self.lean
        image,scale=self.planes[far]
        # The lowest actual toe remains on the water, even when rocking
        # off the heel. Never bend a planted paw into the ground.
        offset=(self.edge @ [sin(angle),cos(angle)]).max()*scale
        c.save()
        c.translate(px,py-offset)
        c.rotate(degrees(angle))
        blit(c,image,-self.x*scale,-self.y*scale)
        c.restore()


class Feet:
    def __init__(self,art):
        self.cels=[]
        for front,sequence in enumerate((HIND,FORE)):
            strips={k:list(leg_strip(art,k)) for k in sorted({row[1] for row in sequence})}
            self.cels.append([(q,LegCel(*strips[k][i],front)) for q,k,i in sequence])

    def paint(self,c,i,leg,dx,dy,align):
        (px,py),phase,pad,lift=leg[3:]
        front=i>=2
        far=i%2==0
        if front:
            root=(895 if far else 951)+dx
            pivot=369+dy
            # At the check step the nearer wrist crosses behind the far
            # one. Aim both elbows at the dark shoulder on the stop cel.
            root+=((888 if far else 918)-root)*align
        else:
            root=(716 if far else 831)+dx
            if far:
                root+=(775-root)*align
            pivot=349+dy
            # The check step keeps the toes down while the heel rises.
            if far and pad>.01 and phase<.738 and not lift:
                phase=.531+.195*pad
            elif far and align>.1 and phase>=.738:
                phase=.726+.274*(phase-.738)/.262
        cel=next(art for q,art in reversed(self.cels[front]) if phase>=q)
        cel.place(c,px,py,(root,pivot),far)


def painted_tail(master):
    # Trace along the irregular edges, keeping the bead on the outer edge.
    p=[(732,286),(703,321),(683,375),(678,382),(673,401),(650,453),
       (633,473),(621,497),(588,526),(555,543),(501,557),(457,564),
       (418,581),(394,603),(375,640),(370,682),(383,707),(398,715),
       (412,711),(429,688),(447,649),(476,632),(511,624),(543,622),
       (575,610),(603,595),(637,572),(655,551),(675,528),(698,490),
       (722,449),(742,405),(759,359),(778,312),(781,282)]
    a=outline(master.shape,p).astype(np.float32)/255
    y,x=np.indices(a.shape,np.float32)
    g=master[:,:,1].astype(np.float32)
    a*=smooth((147-g)/67)*smooth((y-285)/85)
    a=np.maximum(a,outline(a.shape,[(538,611),(550,610),(546,653),
                  (549,677),(541,683),(540,655)])/255*smooth((166-g)/69))
    return crop(master,a,354,278,788,724)

class Kitten:
    def __init__(self,art):
        im=read(art,'alley')
        self.lids=list(eyelids(im,art))
        rear=read(art,'alleyrear')
        cels=art.parent/'art9'
        self.feet=Feet(cels)
        self.tail=painted_tail(im)
        a=mask(im)
        y,x=np.indices(a.shape,np.float32)
        torso=outline(a.shape,[(608,180),(821,178),(865,212),(897,220),
            (940,251),(991,288),(1034,320),(1027,401),(985,456),
            (951,469),(897,486),(884,483),(871,507),(843,544),
            (765,536),(776,487),(763,482),(729,530),(674,531),
            (660,457),(629,406)])/255
        torso*=smooth((541-y)/80)
        torso*=smooth((494-y)/30)+smooth((890-x)/20)*smooth((y-464)/30)
        # Hide the top of the arm behind the shoulder, never in the sky.
        # Stencil the upper ends to the outline of the torso, leaving the
        # entire lower half of every swing free.
        torso*=smooth((x-635+(414-y)*.52)/12)
        self.socket=sk.Path()
        self.socket.addPoly([(664,170),(966,170),(978,366),(975,426),
                             (986,454),(1033,509),(1096,588),(1096,800),
                             (553,800),(553,545),(659,462),(658,397)],True)
        self.torso=crop(im,a*torso,596,169,1040,546)
        self.rear=head(rear,mask(rear))
        collar=smooth((x-881)/38)*smooth((1061-x)/28)*smooth((y-224)/29)
        collar*=smooth((395-y)/39)*smooth((1029-x+.32*(y-253))/19)
        self.neck=crop(im,a*collar,857,208,1069,398)
        self.turn=[self.rear,*turn_cels(cels),head(im,a)]
        # A registered full-body exposure, including the space between toes.
        # Lower boundary excludes the reflected limbs below the waterline.
        self.area=outline(a.shape,[(320,740),(337,588),(530,514),
            (590,443),(594,245),(736,178),(821,179),(835,10),(1154,3),
            (1200,311),(1063,373),(993,610),(947,614),(903,619),
            (874,609),(839,633),(826,681),(784,686),(758,682),
            (731,632),(716,692),(706,731),(687,744),(647,743),
            (626,716),(555,686),(462,697),(413,729)])/255
        self.area*=smooth((144-im[:,:,1].astype(np.float32))/47)
        self.area[:320]=a[:320]*outline(a.shape,[(599,322),(629,168),
            (823,166),(831,1),(1180,1),(1180,322)])[:320]/255
        # Discard water highlights and nearby boots when isolating the
        # hold. Dark reflections below the paw belong to the water pass.
        _,labels,stats,_=cv.connectedComponentsWithStats(
            np.uint8((im[:,:,1]<92)&(self.area>.35)))
        core=np.uint8(labels==1+int(np.argmax(stats[1:,cv.CC_STAT_AREA])))
        self.area*=cv.dilate(core,np.ones((5,5),np.uint8))
        self.area[145:183,967:1007]=1
        self.area[143:171,1065:1081]=1
        self.area[160:258,1070:1175]=np.maximum(self.area[160:258,1070:1175],
            smooth((x[160:258,1070:1175]-1070)/27)*smooth((1174-x[160:258,1070:1175])/46)*
            smooth((y[160:258,1070:1175]-160)/24)*smooth((257-y[160:258,1070:1175])/40))
        self.locked=crop(im,self.area,317,0,1203,750)
        body=smooth((y-260+.36*(959-x))/49)
        body=np.maximum(body,smooth((886-x)/57))
        self.hold=crop(im,self.area*np.maximum(body,torso),317,160,1061,750)
        # Register the final three painted contacts separately.
        def contact(points,top,x0,y0):
            m=outline(a.shape,points)/255
            m*=self.area*smooth((y-top)/44)
            xx,yy,w,h=cv.boundingRect(np.int32(points))
            image,left,up=crop(im,m,xx,yy,xx+w,yy+h)
            return image,left-x0,up-y0
        self.check_legs=[
            contact([(695,402),(769,419),(758,497),(738,583),(714,672),
                     (710,717),(689,745),(640,745),(621,709),(654,562)],
                    421,673,743),
            contact([(784,397),(898,397),(874,513),(843,556),(828,625),
                     (830,688),(748,687),(745,570),(755,507),(777,478)],
                    407,789,683),
            contact([(891,343),(1017,352),(967,500),(976,586),(967,627),
                     (896,626),(862,520),(887,454)],358,917,618)
        ]

    def paint(self,pose,t):
        look=pose['look']
        k=pose['cycle']
        phi=tau*k
        # Ease onto the original drawing only at the calibrated footprint.
        # Release before the checked hind leg breaks contact.
        deviation=abs(k-2.724)
        align=smooth((look-.31)/.33)*smooth(1-max(0,deviation-.019)/.171)
        pinned=deviation<.005
        frame=turn_index(look)
        settle=frame==len(self.turn)-1
        action=1-align
        surf=sk.Surface(1440,810)
        c=surf.getCanvas()
        c.clear(0)
        if not settle:
            dx=(pose['back'][0]-762)*.56*action
            dy=(pose['back'][1]-371)*.61*action
            shift=(pose['shoulder'][0]-899)*.30*action
            breathe=(pose['shoulder'][1]-327)*.4*action
            if not pinned:
                c.save()
                c.translate(dx,dy)
                c.clipPath(self.socket,True)
                c.translate(-dx,-dy)
                for i in ((3,2,0,1) if align>.52 else (2,3,0,1)):
                    if deviation<(.058,.098,.025,.025)[i]:
                        if i!=3:
                            img,x,y=self.check_legs[i]
                            fx,fy=pose['legs'][i][3]
                            blit(c,img,x+fx,y+fy)
                        continue
                    self.feet.paint(c,i,pose['legs'][i],shift if i>=2 else dx,
                                    breathe if i>=2 else dy,align)
                c.restore()
            img,x,y=self.neck
            blit(c,img,x+shift,y+breathe)
            img,x,y=self.turn[frame]
            # The muzzle leads the shoulder. Keep the neck anchored while
            # the ear arcs over it. Use real drawings at every angle.
            c.save()
            c.translate(948+shift,268+breathe)
            c.rotate(action*(2.3*sin(t*3)+2.9*sin(pi*look)))
            c.translate(-948,-268)
            blit(c,img,x+action*5*sin(phi-1),y+action*(pose['head'][1]-171)*.48)
            c.restore()
            if pinned:
                img,x,y=self.hold
                # All feet register to within two pixels. Hold the contact
                # while the head completes its rotation above the shoulders.
                x0,y0=pose['legs'][0][3]
                blit(c,img,x+x0-673,y+y0-743)
                return surf.makeImageSnapshot()
            img,x,y=self.torso
            c.save()
            c.translate(760+dx,353+dy)
            c.rotate((breathe-dy)*.20)
            c.scale(1+(shift-dx)*.0035,1)
            blit(c,img,x-760,y-353)
            c.restore()
            img,x,y=self.tail
            c.save()
            c.translate(747+dx,315+dy)
            px,py=pose['tail'][-1]
            c.rotate((400-px+712-py)*.072*action)
            blit(c,img,x-747,y-315)
            c.restore()
        else:
            img,x,y=self.locked
            blit(c,img,x,y)
            lid=round(7*pose['blink'])
            if lid:
                blit(c,self.lids[lid-1],944,123)
        return surf.makeImageSnapshot()
