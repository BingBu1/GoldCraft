"""Low locomotion for Siren Head, in the original rig's floor coordinates."""
from math import cos, pi, sin
import numpy as np

SIT_FRAMES = 113             # 2.8 seconds to settle on the haunches.
CYCLE_FRAMES = 145           # 3.6 seconds between left-foot contacts.
STRIDE = 28.0
SWEEP_FRAMES = 93
SWEEP_CONTACT = range(34, 49)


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


def sweep(standing, frame, ease, curve):
    """Plant the left hand, coil to the right, then rake across the floor."""
    pose = low_pose(standing, 0, ease)
    load = ease(frame / 29) * (1 - ease((frame - 31) / 15))
    follow = ease((frame - 33) / 17) * (1 - ease((frame - 54) / 38))
    pose["root"] += load * np.array([-1.5, 1.9, -1.2]) + follow * np.array([1.6, 1.2, -.8])
    pose["pelvis"] += load * np.array([-2, 4, -9]) + follow * np.array([3, 5, 9])
    pose["chest"] += load * np.array([-3, 6, -24]) + follow * np.array([4, 5, 23])
    # The heavy horns lag behind the shoulders before settling back into the low gait.
    horn_turn = curve(frame, [(0, 0), (22, -8), (34, -13), (44, -4), (55, 17), (68, 12), (92, 0)])[0]
    pose["head"] += [1.5 * follow, 4 * load + 5 * follow, horn_turn]
    pose["shrug"] += [2.5 * load, -2 * load + 3 * follow]
    home = pose["absolute_hands"][1].copy()
    # Wrist positions form an arc around the right shoulder. The left palm and
    # both soles keep their floor contacts throughout the windup and recovery.
    pose["absolute_hands"][1] = curve(frame, [
        (0, *home), (12, 22, -24, 10), (26, 9, -39, 13), (32, 8, -40, 13),
        (35, 19, -41, 12), (39, 40, -30, 10), (42, 48, -9, 9),
        (45, 46, 13, 9), (49, 34, 30, 11), (55, 28, 32, 11),
        (65, 38, 15, 12), (77, 38, -7, 10), (92, *home),
    ])
    extension = ease((frame - 22) / 13) * (1 - ease((frame - 54) / 25))
    lateral = curve(frame, [(0, -.2), (32, -.87), (40, -.48), (44, .20), (51, .75), (92, -.2)])[0]
    pose["fingers"][1] = [.74 + .18 * extension, lateral, -.72 + .51 * extension]
    pose["curl"][1] += 12 * load - 21 * extension
    pose["elbow_clearance"] = ease((frame - 15) / 20) * (1 - ease((frame - 71) / 21))
    return pose
