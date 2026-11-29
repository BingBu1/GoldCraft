"""Low locomotion for Siren Head, in the original rig's floor coordinates."""
from math import cos, pi, sin
import numpy as np

SIT_FRAMES = 113             # 2.8 seconds to settle on the haunches.
CYCLE_FRAMES = 145           # 3.6 seconds between left-foot contacts.
STRIDE = 28.0


def low_pose(standing, phase, ease):
    a = 2 * pi * phase
    pose = {key: value.copy() for key, value in standing.items()}
    # Hips sit behind the heels. Shoulders reach past the knees while the horns
    # remain angled sideways. The pelvis shifts over the next supporting foot.
    pose["root"] = np.array([-9.5 - 0.55 * cos(2*a), 2.25*sin(a+.22), 10.5 - .55*cos(2*a)])
    pose["pelvis"] = np.array([-4.2*sin(a), 40.0 - 2*cos(2*a), -3.6*cos(a)])
    pose["chest"] = np.array([3.2*sin(a-.25), 79.5 - 1.9*cos(2*a-.24), 3.9*cos(a-.42)])
    pose["head"] = np.array([-15+2.1*sin(a-.5), 98.0-2.0*cos(2*a-.65), -9+3.0*cos(a-.8)])
    pose["shrug"] = np.array([3.5+1.8*cos(a), -1.0-2*cos(a-.15)])
    pose["curl"] = np.array([31-6*sin(a), 26+5*sin(a)])
    pose["hand_blend"] = 1.0
    wrists = []
    for side, sign in enumerate((1,-1)):
        q = (phase+.5*side) % 1.0
        support = .64
        air = max(0.0, (q-support)/(1.0-support))
        # The loaded sole travels at the exact negative entity speed.
        x = standing["feet"][side,0] + STRIDE*(.5*side-q+ease(air))
        sole_lift = sin(pi*air)**2
        pose["feet"][side] = [x, sign*(8.5+.8*side+1.5*sole_lift), 3.5*sole_lift,
                               -2.0 + 12.0*sole_lift, sign*5.0]
        # Opposite forelimb takes the load before the foot comes off the floor.
        hand_phase = (q+.5+.055) % 1.0
        hand_air = max(0.0,(hand_phase-.63)/.37)
        lift = sin(pi*hand_air)**2
        wrists.append([30.5-STRIDE*hand_phase+STRIDE*ease(hand_air),
                       sign*(14.5+2.1*lift), 7.8+4.5*lift])
        pose["fingers"][side] = [.74, sign*.20, -.72]
    pose["absolute_hands"] = np.asarray(wrists)
    return pose


def sit(standing, frame, ease):
    low = low_pose(standing, 0, ease)
    t = frame/(SIT_FRAMES-1)
    # Distinct onsets impart weight: hips give first, then sternum, then horns.
    # A small counter-movement at the bottom dies out before contact holds.
    result = {key: value.copy() for key,value in standing.items()}
    for key, begin, end in (("root",.025,.86),("pelvis",0,.84),("chest",.09,.88),
                            ("head",.16,.96),("feet",0,.62),("shrug",.12,.93),
                            ("fingers",.14,.82),("curl",.16,.9)):
        f = ease((t-begin)/(end-begin))
        result[key] = standing[key] + (low[key]-standing[key])*f
    dip = sin(pi*min(1.0,max(0.0,(t-.62)/.36)))**2
    result["root"][2] -= 1.15*dip
    result["head"][1] += 3.7*dip
    result["root"][1] += 1.1*sin(pi*min(1.0,t/.66))**2
    result["absolute_hands"] = low["absolute_hands"]
    result["hand_blend"] = ease((t-.13)/.64)
    return result


def fall(standing, frame, ease):
    """Buckle one support, drop the horns, then let the torso settle under cover."""
    pose = low_pose(standing, 0, ease)
    brace = ease(frame / 27)
    slump = ease((frame - 19) / 46)
    settle = ease((frame - 61) / 30)
    pose["root"] += np.array([-2.6*slump, 2.2*slump, -2.8*slump])
    pose["pelvis"] += np.array([11*slump, 2.5*slump, -4*slump])
    pose["chest"] += np.array([17*slump, 9*slump, -4.5*brace])
    pose["head"] += np.array([26*slump, 16*slump + 3*settle, -9*brace])
    pose["absolute_hands"] += [[2.7*brace, 2.5*slump, 0], [2.4*slump, -1.6*slump, 0]]
    pose["curl"] -= np.array([9*settle, 5*settle])
    return pose
