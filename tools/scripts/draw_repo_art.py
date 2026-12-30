"""Draws the repository's own pictures (docs/images): banner, divider and social preview.
Everything here is drawn from scratch in the mood of the title screen. Nothing is read from the game."""
import math, os, random, sys

# single-stroke letters on a grid 10 wide and 14 high, corners rounded by the quadratic curves
L = {
 'A': (10, "M0 14V5Q0 0 5 0Q10 0 10 5V14M0 9H10"), 'B': (10, "M0 0H6Q9 0 9 3.3T6 6.6H0M6 6.6Q10 6.6 10 10.3T6 14H0V0"),
 'C': (10, "M10 0H5Q0 0 0 5V9Q0 14 5 14H10"), 'E': (9, "M9 0H4Q0 0 0 4V10Q0 14 4 14H9M0 7H7.5"),
 'F': (9, "M9 0H4Q0 0 0 4V14M0 7H7"), 'G': (10, "M10 0H5Q0 0 0 5V9Q0 14 5 14H10V7.5H6"), 'H': (10, "M0 0V14M10 0V14M0 7H10"), 'I': (0, "M0 0V14"), 'L': (9, "M0 0V10Q0 14 4 14H9"),
 'M': (12, "M0 14V0L6 8L12 0V14"), 'N': (10, "M0 14V0L10 14V0"), 'O': (10, "M5 0H5Q10 0 10 5V9Q10 14 5 14Q0 14 0 9V5Q0 0 5 0Z"), 'P': (10, "M0 14V0H6Q10 0 10 4T6 8H0"),
 'R': (10, "M0 14V0H6Q10 0 10 4T6 8H0M5 8L10 14"), 'S': (9, "M9 0H4Q0 0 0 3.5T4 7H5Q9 7 9 10.5T5 14H0"), 'T': (10, "M0 0H10M5 0V14"),
 'U': (10, "M0 0V9Q0 14 5 14T10 9V0"), 'V': (10, "M0 0L5 14L10 0"), 'W': (13, "M0 0L3 14L6.5 4L10 14L13 0"), 'X': (10, "M0 0L10 14M10 0L0 14"), 'Y': (10, "M0 0L5 7L10 0M5 7V14"), ' ': (5, ""),
}

def word(text, x, y, s, gap=5.0, slant=-14, **a):
    w = sum(L[c][0] + gap for c in text) - gap
    out, px = [], 0
    for c in text:
        if L[c][1]:
            out.append(f'<path transform="translate({px:.1f} 0)" d="{L[c][1]}"/>')
        px += L[c][0] + gap
    attr = ' '.join(f'{k.replace("_", "-")}="{v}"' for k, v in a.items())
    return f'<g transform="translate({x - w * s / 2:.1f} {y:.1f}) scale({s}) translate(0 7) skewX({slant}) translate(0 -7)" fill="none" stroke-linecap="round" stroke-linejoin="round" {attr}>{"".join(out)}</g>'

DEFS = '''<defs>
<linearGradient id="fire" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#8a1a02"/><stop offset=".3" stop-color="#d95406"/><stop offset=".55" stop-color="#7a1403"/><stop offset=".8" stop-color="#c26a08"/><stop offset="1" stop-color="#4a1202"/></linearGradient>
<linearGradient id="edge" x1="0" x2="1"><stop offset="0" stop-color="#ffcf5a" stop-opacity="0"/><stop offset=".5" stop-color="#ffe9b0"/><stop offset="1" stop-color="#ffcf5a" stop-opacity="0"/></linearGradient>
<linearGradient id="dark" x1="0" y1="0" x2="0" y2="1"><stop offset=".55" stop-color="#1c0703" stop-opacity="0"/><stop offset="1" stop-color="#1c0703" stop-opacity=".75"/></linearGradient>
<filter id="soft" x="-30%" y="-30%" width="160%" height="160%"><feGaussianBlur stdDeviation="28"/></filter>
<filter id="glow" x="-10%" y="-60%" width="120%" height="220%"><feGaussianBlur stdDeviation="9"/></filter>
</defs>'''

def sky(w, h, r):
    """flames: soft blobs, and long bands that bend across the picture"""
    o = [f'<rect width="{w}" height="{h}" fill="url(#fire)"/><g filter="url(#soft)">']
    for _ in range(26):
        c = r.choice(['#ff9a14', '#ffb82e', '#b8320a', '#3a0b02', '#7d8a10', '#e0480a', '#5a1604'])
        o.append(f'<ellipse cx="{r.uniform(0, w):.0f}" cy="{r.uniform(0, h):.0f}" rx="{r.uniform(60, 210):.0f}" ry="{r.uniform(14, 60):.0f}" fill="{c}" opacity="{r.uniform(.35, .75):.2f}" transform="rotate({r.uniform(-24, 14):.0f} {w // 2} {h // 2})"/>')
    o.append('</g>')
    for i in range(5):
        y, b = h * (.12 + .2 * i), r.uniform(-60, 60)
        o.append(f'<path d="M-20 {y:.0f}Q{w * .4:.0f} {y + b:.0f} {w + 20} {y - b * .5:.0f}" fill="none" stroke="#ffb53a" stroke-width="{r.uniform(3, 11):.0f}" opacity=".22"/>')
    return ''.join(o)

def picture(w, h, seed, name, sub, note):
    r, m, s = random.Random(seed), h * .44, w / 200
    p = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}" role="img" aria-label="Alter Echo, unofficial PC port">', DEFS,
         f'<clipPath id="r"><rect width="{w}" height="{h}" rx="{0 if note else 14}"/></clipPath><g clip-path="url(#r)">', sky(w, h, r)]
    # the echo: the same word again, larger and only as outlines
    p.append(word('ECHO', w * .60, m - 7 * s * 2.7, s * 2.7, 6, stroke='#ffc21f', stroke_width=3.4, opacity='.5'))
    p.append(word('ECHO', w * .60, m - 7 * s * 2.7, s * 2.7, 6, stroke='#a3380a', stroke_width=2.6, opacity='.9'))
    for d, t, a in ((-11, 6, .35), (-4, 8, .5), (5, 5, .35), (11, 3, .3)):
        p.append(f'<rect y="{m + d * s * .8 - t:.1f}" width="{w}" height="{t * 2}" fill="url(#edge)" opacity="{a}"/>')
    p.append(f'<rect width="{w}" height="{h}" fill="url(#dark)"/>')
    y = m - 7 * s
    p.append(word(name, w / 2, y, s, stroke='#ffb53a', stroke_width=4.6, filter='url(#glow)', opacity='.85'))
    p.append(word(name, w / 2 + 3, y + 4, s, stroke='#3a0b02', stroke_width=3.3, opacity='.8'))
    p.append(word(name, w / 2, y, s, stroke='#fff6c8', stroke_width=3.1))
    p.append(f'<rect y="{m - 1:.1f}" width="{w}" height="1.6" fill="url(#edge)"/>')
    k = s * .3
    p.append(word(sub, w / 2 + 2, h * .76 + 2, k, 6, stroke='#2a0802', stroke_width=2.6))
    p.append(word(sub, w / 2, h * .76, k, 6, stroke='#ffb48c', stroke_width=2.1))
    if note:
        p.append(word(note, w / 2, h * .88, s * .2, 6, stroke='#d9b6ff', stroke_width=2))
    p.append('</g></svg>')
    return ''.join(p)

def divider(w=1000, h=14):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}"><defs><linearGradient id="g" x1="0" x2="1"><stop offset="0" stop-color="#e0480a" stop-opacity="0"/>'
            '<stop offset=".3" stop-color="#e0480a"/><stop offset=".5" stop-color="#ffb82e"/><stop offset=".7" stop-color="#e0480a"/><stop offset="1" stop-color="#e0480a" stop-opacity="0"/></linearGradient></defs>'
            f'<rect y="6" width="{w}" height="2.5" rx="1" fill="url(#g)"/><rect x="{w / 2 - 5}" y="0" width="10" height="14" rx="3" fill="#8a3ff0" stroke="#5a1fb0"/></svg>')

out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'docs', 'images')
os.makedirs(out, exist_ok=True)
for n, t in (('banner.svg', picture(1200, 360, 7, 'ALTER ECHO', 'UNOFFICIAL PC PORT', '')),
             ('social_preview.svg', picture(1280, 640, 7, 'ALTER ECHO', 'UNOFFICIAL PC PORT', 'BRING YOUR OWN COPY OF THE GAME')),
             ('divider.svg', divider())):
    with open(os.path.join(out, n), 'w', encoding='utf-8', newline='\n') as f:
        f.write(t + '\n')
