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
def cut_sheet(art, sheet):
    name = 'eyelid' if sheet == 'blink' else 'head' + sheet
    image = cv.imdecode(np.fromfile(art / (name + '.png'), np.uint8), 1)
    h, w = image.shape[:2]
    return [cv.resize(image[y*h//2:(y+1)*h//2, x*w//4:(x+1)*w//4],
                      (320, 320), interpolation=cv.INTER_AREA)
            for y in range(2) for x in range(4)]



# X,Y are the top-left corners of registered 320 unit head boards.
# Only intermediate angles use separate cels. Both end poses and their
# shoulder silhouettes come from the full-size scene masters.
TURN = [
    ('01',1,843,19,.922),('01',2,843,19,.922),('01',3,843,19,.922),
    ('01',4,841,18,.931),('01',5,840,17,.94),('01',6,840,17,.94),
    ('12',3,845,18,.95),('12',4,846,18,.95),('12',5,845,18,.95),
    ('12',6,844,18,.95),('23',0,839,17,.961),('23',1,839,17,.966),
    ('23',2,839,17,.97),('23',3,838,19,.98),('23',4,838,19,.98),
    ('23',5,836,19,.99),('34',1,828,18,1.),('34',2,825,18,1.01),
    ('34',3,825,17,1.014),('34',4,824,16,1.02),
]


def paper(im):
    # Flood from outside. Pale iris/pupil glints are inside the ink contour.
    g=im[:,:,1].astype(np.float32)
    outside=np.uint8(g >= 127)
    cv.floodFill(outside,None,(0,0),2)
    a=np.where(outside==2,clip((197-g)/130),1.).astype(np.float32)
    a[:3]=a[-3:]=a[:,:3]=a[:,-3:]=0
    a*=smooth((np.minimum(np.arange(320),np.arange(319,-1,-1))-2)/12)
    rgb=(im.astype(np.float32)-(1-a[:,:,None])*[135,161,192])
    return np.uint8(np.clip(rgb,0,255)),a


def face_drawing(cell,left,top,size,neck):
    # Register a whole drawing to the nape. The base of the neck extends
    # behind the chin and is hidden by the ink at the top of the shoulder.
    rgb,a=paper(cell)
    transform=np.float32([[size,0,left-804],[0,size,top]])
    drawing=cv.warpAffine(rgba(rgb,a),transform,(390,366))
    y,x=np.indices(drawing.shape[:2],np.float32)
    nape=smooth((y-228)/26)*smooth((360-y)/43)
    nape*=smooth((x-89)/32)*smooth((252-x)/31)
    nape*=smooth((150-neck[:,:,1].astype(np.float32))/60)
    a=drawing[:,:,3].astype(np.float32)/255
    a*=smooth((294-y+.28*(x-140))/46)
    color=neck.astype(np.float32).copy()
    weight=clip(a/(a+nape*(1-a)+1.e-6))
    color+=(drawing[:,:,:3]-color)*weight[:,:,None]
    return rgba(np.uint8(clip(color/255)*255),a+nape*(1-a))


def blink(im,q):
    # Occlude only the exposed eye with the adjoining painted fur. Keep
    # the original irises, highlights, cheek, whiskers and skull untouched.
    out=im.copy()
    for cx,cy,rx,ry,angle in [(988,164,26,20,.19),(1073,156,14,19,.29)]:
        top=cy-ry-3
        left=cx-rx-4
        patch=out[top:cy+ry+4,left:cx+rx+5]
        y,x=np.indices(patch.shape[:2],np.float32)
        v=(x+left-cx)/rx
        h=np.sqrt(clip(1-v*v))
        upper=cy-top+v*angle*rx-(ry+1)*h
        lower=cy-top+v*angle*rx+(ry+1)*h
        closed=cy-top+v*angle*rx+5*h
        lid=upper+q*(closed-upper)
        line=lower+q*(closed-lower)
        shade=smooth(1.2*np.minimum(y-upper+2,lower-y+2))*smooth(9*(1.09-abs(v)))
        matte=shade*clip(np.maximum(lid-y+1,y-line+1))*min(1,4*q)
        fur=im[122:122+len(patch),917:917+patch.shape[1]].astype(np.float32)
        fur=np.minimum(fur,[71.,51.,58.])
        ink=clip(2.3-abs(y-lid))*min(1,q*5)
        fur+=(np.float32([35,19,25])-fur)*ink[:,:,None]
        patch[:]=np.uint8(patch+(fur-patch)*matte[:,:,None])
    return out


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

# Ink landmarks on the original leg drawings. Each horizontal section is
# (height, left contour, right contour). Upper ends continue under the coat.
HAUNCH = [(340,747,888),(390,760,900),(427,771,897),(462,778,887),
           (488,780,880),(510,768,869),(533,754,854),(550,752,836),
           (578,755,820),(606,756,814),(632,755,813),(644,755,821),
           (657,756,823),(673,759,820),(681,765,814),(684,775,804)]
WRIST = [(365,907,1002),(403,918,1003),(437,932,998),(455,933,996),
         (483,941,995),(514,953,996),(538,959,1000),(552,962,1005),
         (562,963,1010),(570,967,1022),(579,971,1025),(585,977,1021),
         (588,982,1013)]
SOLE = [(567,672,711),(586,660,724),(610,655,725),(645,648,716),
        (675,640,711),(690,636,711),(705,635,710),(720,639,705),
        (735,646,699),(742,655,689)]


class Drawing:
    """Ink a projected chain from measured cross-sections of the painted limb."""
    def __init__(self,im,edge,blend=0):
        row=np.arange(edge[0][0],edge[-1][0]+1,2,dtype=np.float32)
        y,l,r=np.array(edge,np.float32).T
        left=np.interp(row,y,l).astype(np.float32)
        right=np.interp(row,y,r).astype(np.float32)
        center=(left+right)*.5
        radius=(right-left)*.5
        # Extract the actual ink line, with subpixel coverage on both sides.
        u=np.linspace(-1,1,112,dtype=np.float32)[None,:]
        art=cv.remap(im,center[:,None]+radius[:,None]*u,
                     np.broadcast_to(row[:,None],(len(row),112)),cv.INTER_LINEAR)
        edge_weight=smooth((abs(u)-.82)*7)
        a=1-edge_weight*smooth((art[:,:,1].astype(np.float32)-76)/58)
        art=np.minimum(art, np.uint8(255-135*edge_weight[:,:,None]))
        art=np.uint8(art*(1-.22*smooth((abs(u)-.92)*13)[:,:,None]))
        if blend:
            a*=smooth((row[:,None]-row[0])/blend)
        # Far limbs are in the reflected shadow of the torso.
        self.textures=[surface(rgba(np.uint8(art*light),a)) for light in (1,.875)]
        self.row=row
        self.radius=radius
        self.center=center
        self.uv=[sk.Point(x,y) for y in range(len(row)) for x in (0,111)]

    def project(self,c,x,y,r,far,opacity=1):
        pos=np.empty((len(x)*2,2),np.float32)
        pos[::2,0]=x-r
        pos[1::2,0]=x+r
        pos[::2,1]=pos[1::2,1]=y
        mesh=sk.Vertices.MakeCopy(sk.Vertices.kTriangleStrip_VertexMode,
            [sk.Point(*p) for p in pos.tolist()],self.uv)
        tex=self.textures[far]
        c.drawVertices(mesh,sk.Paint(Shader=tex.makeShader(
            sk.TileMode.kClamp,sk.TileMode.kClamp,sample),Alphaf=float(opacity)))


class Feet:
    def __init__(self,master,cross):
        self.hind=Drawing(master,HAUNCH)
        self.front=Drawing(cross,WRIST)
        self.sole=Drawing(master,SOLE,58)

    def paint(self,c,i,leg,dx,dy,align):
        (hip,_),(knee,ky),(ankle,ay),(px,py),phase,pad,lift=leg
        front=i>=2
        far=i%2==0
        # Three ordered depth planes: femur, hock, metatarsals. Compute
        # the projected centre and radius of each section in joint space.
        # Keep toes in world space throughout the support interval.
        if front:
            art=self.front
            root=(900 if far else 955)+dx
            pivot=365+dy
            bend=hip*.25+knee*.19+root*.34+px*.22
            joint=px-13+lift*17
            hinge=py-77+lift*6
            target=px-6
            extent=588
            radius=.995+.075*lift
            fold=smooth((phase-.646)/.096)*smooth((.998-phase)/.132)
        else:
            art=self.hind
            root=(713 if far else 828)+dx
            pivot=340+dy
            bend=.46*root+.26*knee+.28*px+8
            joint=.50*ankle+.40*px+.10*bend-9*lift+6*pad
            hinge=py-141-22*pad+16*lift
            target=px-4
            extent=684
            radius=1.025+.036*cos(phase*tau)
            fold=0
        hinge=max(hinge,pivot+115)
        knee_y=pivot+(hinge-pivot)*(.50 if front else .58)
        knee_y+=min(10,max(-10,(ky-knee_y)*.22))
        mid=444 if front else 463
        low=514 if front else 543
        end=552 if front else 636
        h=np.interp(art.row,[art.row[0],mid,low,end,extent],[0,1,2,3,4]).astype(np.float32)
        x=curve(h,[root,bend,joint,target-5,target+4])
        y=curve(h,[pivot,knee_y,hinge,py-(36 if front else 48),py])
        x+=smooth((art.row-end)/(extent-end))*(art.center-art.center[-1])
        r=art.radius*radius*(.95 if far else 1.)
        # Pivot the paw about the toes. The pad painting replaces the
        # planted silhouette as the sole starts to face the camera.
        if front:
            # Flex the wrist inward without overlaying a second paw.
            u=smooth((h-1.55)/2.22)
            x+=fold*(13*np.sin(u*pi)-4*u)
            r*=1-.18*fold*u
            goal=917 if far else 937
            x+=(np.interp(y,[365,435,490,551,590,618],
                [932,924,912,914,goal-3,goal])-x)*align
        else:
            x-=pad*smooth((h-2)*.5)*4
            r*=1-.17*pad*smooth((h-2)*.5)
            if far:
                shaped=np.interp(y,[340,452,522,556,591,668,743],
                    [709,718,713,701,692,680,673])
            else:
                shaped=art.center
                y+=(art.row-y)*align
            x+=(shaped-x)*align
        art.project(c,x,y,r,far)
        if pad>.025 and not front:
            sole=self.sole
            h=(sole.row-567)/175
            s=.31+.69*pad
            x=px+(sole.center-673)*s+(joint-px-18*s)*(1-h)
            y=py-(743-sole.row)*s
            sole.project(c,x,y,sole.radius*(.84+.17*pad),far,smooth(pad*2.25))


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
        self.master=im=read(art,'alley')
        rear=read(art,'alleyrear')
        cross=read(art,'alleycross')
        self.feet=Feet(im,cross)
        self.tail=painted_tail(im)
        self.mask=a=mask(im)
        y,x=np.indices(a.shape,np.float32)
        torso=outline(a.shape,[(608,180),(821,178),(865,212),(897,220),
            (940,251),(991,288),(1034,320),(1027,401),(985,456),
            (951,469),(897,486),(884,483),(871,507),(843,544),
            (765,536),(776,487),(763,482),(729,530),(674,531),
            (660,457),(629,406)])/255
        torso*=smooth((541-y)/80)
        torso*=smooth((494-y)/30)+smooth((890-x)/20)*smooth((y-464)/30)
        torso*=smooth((x-652+(414-y)*.41)/17)
        self.torso=crop(im,a*torso,596,169,1040,546)
        self.rear=head(rear,mask(rear))
        collar=smooth((x-881)/38)*smooth((1061-x)/28)*smooth((y-224)/29)
        collar*=smooth((395-y)/39)
        self.neck=crop(im,a*collar,857,208,1069,398)
        boards={k:cut_sheet(art,k) for k in ('01','12','23','34')}
        self.turn=[self.rear]
        for k,i,left,top,scale in TURN:
            pixels=face_drawing(boards[k][i],left,top,scale,im[:366,804:1194])
            self.turn.append((surface(pixels),804,0))
        self.turn.append(head(im,a))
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
        self.area[145:183,967:1007]=1
        self.area[143:171,1065:1081]=1
        self.area[160:258,1070:1175]=np.maximum(self.area[160:258,1070:1175],
            smooth((x[160:258,1070:1175]-1070)/27)*smooth((1174-x[160:258,1070:1175])/46)*
            smooth((y[160:258,1070:1175]-160)/24)*smooth((257-y[160:258,1070:1175])/40))
        self.locked=crop(im,self.area,317,0,1203,750)

    def paint(self,pose,t):
        look=pose['look']
        k=pose['cycle']
        phi=tau*k
        # Ease onto the original drawing only at the calibrated footprint.
        # Release before the checked hind leg breaks contact.
        align=smooth((look-.65)/.31)*smooth(1-abs(k-2.724)/.20)
        settle=round(look*(len(self.turn)-1))==len(self.turn)-1
        action=1-align
        surf=sk.Surface(1440,810)
        c=surf.getCanvas()
        c.clear(0)
        if not settle:
            dx=(pose['back'][0]-762)*.56*action
            dy=(pose['back'][1]-371)*.61*action
            shift=(pose['shoulder'][0]-899)*.30*action
            breathe=(pose['shoulder'][1]-327)*.4*action
            for i in (2,3,0,1):
                self.feet.paint(c,i,pose['legs'][i],shift if i>=2 else dx,
                                breathe if i>=2 else dy,align)
            img,x,y=self.neck
            blit(c,img,x+shift,y+breathe)
            img,x,y=self.turn[round(look*(len(self.turn)-1))]
            # The muzzle leads the shoulder. Keep the neck anchored while
            # the ear arcs over it. Use real drawings at every angle.
            c.save()
            c.translate(948+shift,268+breathe)
            c.rotate(action*(2.3*sin(t*3)+2.9*sin(pi*look)))
            c.translate(-948,-268)
            blit(c,img,x+action*5*sin(phi-1),y+action*(pose['head'][1]-171)*.48)
            c.restore()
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
            c.rotate((400-px+712-py)*.072)
            blit(c,img,x-747,y-315)
            c.restore()
        else:
            img,x,y=self.locked
            if pose['blink']>.002:
                img,x,y=crop(blink(self.master,pose['blink']),self.area,317,0,1203,750)
            blit(c,img,x,y)
        return surf.makeImageSnapshot()
