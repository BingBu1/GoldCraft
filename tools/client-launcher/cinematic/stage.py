"""Bake a Blender blocking scene and a screen-space exposure sheet for the cel compositor."""
import json
import sys
from math import floor, pi, sin, cos, tau, hypot, sqrt
from pathlib import Path

import bpy
from mathutils import Vector

N = 480
scene = bpy.context.scene
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.render.fps = 60
scene.frame_start, scene.frame_end = 1, N
scene.render.resolution_x, scene.render.resolution_y = 1440, 810
scene.render.resolution_percentage = 100
# 100 art units per Blender unit. X crosses the lane, Y runs along it.
camera=bpy.data.cameras.new('Ink')
camera.type='ORTHO'
camera.ortho_scale=14.4
view=bpy.data.objects.new('Tracking camera',camera)
scene.collection.objects.link(view)
scene.camera=view
direction=Vector((-.411,.912,-.397)).normalized()
view.rotation_euler=direction.to_track_quat('-Z','Y').to_euler()
basis=view.rotation_euler.to_matrix().transposed()
view.location=basis.transposed() @ Vector((-.42,3.00,21))
def project(p):
    x,y,z=basis @ Vector(p)
    return [round(762+x,3),round(705-y,3)]
items={}
def pin(name,p,frame):
    if name not in items:
        obj=bpy.data.objects.new(name,None)
        scene.collection.objects.link(obj)
        obj.empty_display_size=.095
        obj.empty_display_type='SPHERE'
        items[name]=obj
    obj=items[name]
    obj.location=Vector(p)*.01
    obj.keyframe_insert(data_path='location',frame=frame+1)
    return project(p)

def timing(name,keys):
    action=bpy.data.actions.new(name)
    fc=action.fcurves.new(data_path='location',index=0)
    for t,v in keys:
        p=fc.keyframe_points.insert(t*60,v)
        p.interpolation='BEZIER'
        p.handle_left_type=p.handle_right_type='AUTO_CLAMPED'
    fc.update()
    return fc.evaluate

# Animate the whole locomotion cycle on one variable clock. Contact positions
# are fixed in the world while the camera travels. Hesitate at the glance.
pace=timing('Follow',[(-1,-1.08),(0,0),(1.48,1.66),(2.37,2.53),(2.76,2.724),(4.28,2.724),(4.84,3.11),(5.83,4.07),(7.34,5.29),(8,6),(9,7.08)])
yaw=timing('Look over shoulder',[(0,0),(1.78,0),(2.06,.047),(2.24,.172),(2.61,.758),(2.86,.978),(3.02,1),(4.00,1),(4.21,.922),(4.49,.46),(4.79,.049),(5.08,0),(8,0)])
nod=timing('Lift chin',[(0,0),(1.54,0),(1.96,-9),(2.36,14),(2.73,6),(3.05,-7),(3.46,-9),(3.85,-5),(4.28,17),(4.72,9),(5.36,0),(8,0)])
blink=timing('Blink',[(0,0),(3.62,0),(3.69,1),(3.72,1),(3.84,0),(8,0)])
# A digitigrade leg consists of a two-link chain plus a free hock and toes.
def joint(root,end,a,b,bend):
    x,y,z=root
    _,ey,ez=end
    dy,dz=ey-y,ez-z
    d=hypot(dy,dz)
    reach=(a*a-b*b+d*d)/(2*d)
    depth=sqrt(max(0,a*a-reach*reach))*bend
    return ((x+end[0])/2,y+(reach*dy-depth*dz)/d,z+(reach*dz+depth*dy)/d)

def smooth(x):
    x=min(1,max(0,x))
    return x*x*(3-2*x)
def limb(k,side,front,n):
    name=('Front' if front else 'Hind')+('.R' if side==1 else '.L')
    q=(k-(.212 if front else 0)-(.5 if side>0 else 0))%1
    # The paw continues rearward just after lift. Match velocity on touchdown.
    # Leave the trailing foot planted while listening. Fore/hind contacts on
    # the same side share a world coordinate 0.788 strides apart.
    hold=not front and side==-1 and 2<=k<3
    stance=.738 if hold else (.643 if front else .625)
    u=max(0,(q-stance)/(1-stance))
    lift=sin(pi*u)**1.48*(1+.22*cos(pi*u))
    pad=smooth(u/.21)*(1-smooth((u-.31)/.41))
    # Calibrate the four support tracks on the painted perspective. The
    # penultimate forestep checks short to let the other paw tuck alongside.
    # Change footprint only while airborne. Stance velocity stays identical.
    index = (2 if front else 0) + int(side>0)
    stride=283
    y=226 if front else 0
    x=side*(38 if front else 49)
    step=floor(k-(.212 if front else 0)-(.5 if side>0 else 0))
    def target(j):
        if j%6==2:
            return [(673,743,.724),(789,683,.224),(917,618,.512),(940,611,.012)][index]
        return [(712,706,.31),(782,716,.31),(878,616,.31),(951,629,.31)][index]
    along=basis @ Vector((0,stride,0))
    def contact(j):
        u,v,r=target(j)
        # Solve the intersection of the sight line with the water plane.
        px=u-762+along.x*r
        py=705-v+along.y*r
        a=basis.transposed() @ Vector((px,py,0))
        z=basis.transposed() @ Vector((0,0,1))
        return a-z*(a.z/z.z)
    paw=contact(step).lerp(contact(step+1),smooth(u))
    paw.y+=stride*(-q+smooth(u))
    paw.x+=side*8*lift
    paw.z=(46 if front else 64)*lift
    # At the long pause the rear toes still touch water but the heel is up.
    if hold:
        pad=max(pad,smooth((q-.535)/.181)*(1-smooth((u-.31)/.41)))
    roll=sin(tau*(q-.095))
    root=(x+16*sin(tau*k)+14*yaw(n)*front,y+29*roll,(300 if front else 357)+5*sin(2*tau*(q-.12))+13*roll)
    ankle=(paw[0],paw[1]+(-19+60*pad if front else -53+96*pad),paw[2]+(63 if front else 117)+13*pad-17*lift)
    knee=joint(root,ankle,145 if front else 152,146 if front else 156,-1 if front else 1)
    return [*[pin(name+'.'+j,p,n) for j,p in zip(('pivot','fold','ankle','pad'),(root,knee,ankle,paw))],round(q,6),round(pad,4),round(lift,4)]

def bake(dest):
    table=[]
    for n in range(N):
        k=pace(n)
        phi=tau*k
        t=tau*n/N
        back=pin('Lumbar',(17*sin(phi+.45),0,358+9*sin(2*phi-1.42)+2*sin(t*3)),n)
        shoulder=pin('Scapula',(14*sin(phi-1.6)+21*yaw(n),322,300+10*sin(2*phi-3.9)+3*sin(t*3)),n)
        a=yaw(n)
        head=pin('Skull',(9*sin(phi-1.1)+42*sin(pi*a*.83),475-45*a,422+5*sin(2*phi-4)-nod(n)+2*sin(t*3)),n)
        feet=[limb(k,side,front,n) for front in (False,True) for side in (-1,1)]
        tail=[]
        # Successive tail joints follow the hips with a phase lag and damping.
        # Tail trajectory in the camera basis. The dimensional chain keeps
        # the artist's low hook at rest. Angle waves travel from base to tip.
        rest=[(747,315),(715,397),(674,485),(624,544),(559,581),
              (498,592),(450,607),(412,636),(401,674),(400,712)]
        p=basis.transposed() @ Vector((-15,390,60))
        tail.append(pin('Tail.00',p,n))
        for i,((x,y),(xx,yy)) in enumerate(zip(rest,rest[1:])):
            dx,dy=xx-x,yy-y
            angle=.12*sin(2*t-.36*i)+.082*sin(phi-.46*i)+.054*cos(t-.51*i)
            angle*=1-smooth((a-.29)/.70)
            sx=dx*cos(angle)-dy*sin(angle)
            sy=dy*cos(angle)+dx*sin(angle)
            p+=basis.transposed() @ Vector((sx,-sy,18))
            tail.append(pin('Tail.%02d'%(i+1),p,n))
        table.append(dict(cycle=k,look=yaw(n),blink=blink(n),back=back,shoulder=shoulder,head=head,legs=feet,tail=tail))
    scene.frame_set(1)
    for obj in items.values():
        for fc in obj.animation_data.action.fcurves:
            for p in fc.keyframe_points:p.interpolation='LINEAR'
    for name,frame in [('Heel lift',38),('Listen',111),('Glance',181),('Blink',222),('Face forward',301)]:
        scene.timeline_markers.new(name,frame=frame)
    dest.mkdir(exist_ok=True,parents=True)
    (dest/'poses.json').write_text(json.dumps(table,separators=(',',':')))
    bpy.context.preferences.filepaths.save_version=0
    bpy.ops.wm.save_as_mainfile(filepath=str(dest.resolve()/'tracking.blend'),compress=True)
if __name__=='__main__':bake(Path(sys.argv[-1]))
