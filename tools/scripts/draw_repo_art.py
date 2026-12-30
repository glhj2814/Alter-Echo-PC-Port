"""Draws the repository's own pictures (docs/images): banner, section lines, badges and social preview.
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
 'D': (10, "M0 0H4Q10 0 10 7T4 14H0V0"), 'K': (10, "M0 0V14M10 0L0 8M4 5L10 14"), 'Z': (10, "M0 0H10L0 14H10"), '0': (9, "M4.5 0Q9 0 9 5V9Q9 14 4.5 14Q0 14 0 9V5Q0 0 4.5 0Z"),
 '1': (3, "M0 2.5L3 0V14"), '2': (9, "M0 3Q0 0 4.5 0T9 4Q9 6 6 8.5L0 14H9"), '4': (9, "M7 14V0L0 10H9"),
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

# what stands in the middle of a section's line, on a 24 by 24 grid
EMBLEM = {
 'installation': 'M12 3V14M7 9.5L12 14.5L17 9.5M4 15V20H20V15',
 'features': 'M19 3L9 13M19 3V7L11 15L9 13M6 11L13 18M8.5 15.5L4 20',
 'requirements': 'M3 5H21V16H3ZM12 16V20M7 20H17',
 'building': 'M5 9L10 4L14 8L9 13ZM11.5 10.5L20 19',
 'credits': 'M12 3L14.5 9.2L21 9.7L16 14L17.6 20.5L12 17L6.4 20.5L8 14L3 9.7L9.5 9.2Z',
}

def section(name, w=1000, h=56):
    """a section's line: flames that fade out to both sides, and an emblem in the suit's purple"""
    c, m = w / 2, h / 2
    lines = ''.join(f'<path d="M0 {m + d * .3:.1f}Q{w * .25:.0f} {m + d:.1f} {c} {m}T{w} {m - d * .3:.1f}" fill="none" stroke="url(#g)" stroke-width="{t}" opacity="{a}"/>'
                    for d, t, a in ((-30, 2, .55), (26, 1.6, .45), (0, 3, 1)))
    mark = f'<path transform="translate({c - 14.4} {m - 14.4}) scale(1.2)" d="{EMBLEM[name]}" fill="none" stroke-linecap="round" stroke-linejoin="round" '
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}"><defs><linearGradient id="g" gradientUnits="userSpaceOnUse" x1="0" x2="{w}"><stop offset="0" stop-color="#e0480a" stop-opacity="0"/>'
            '<stop offset=".3" stop-color="#e0480a"/><stop offset=".5" stop-color="#ffb82e"/><stop offset=".7" stop-color="#e0480a"/><stop offset="1" stop-color="#e0480a" stop-opacity="0"/></linearGradient>'
            '<radialGradient id="o"><stop offset="0" stop-color="#8a3ff0"/><stop offset="1" stop-color="#3a1080"/></radialGradient></defs>'
            f'{lines}<circle cx="{c}" cy="{m}" r="25" fill="url(#o)" stroke="#ffb82e" stroke-width="2.5"/>{mark}stroke="#fff6c8" stroke-width="1.9"/></svg>')

def badge(text):
    s = .95
    w = sum(L[c][0] + 5 for c in text) * s + 34
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w:.0f} 32" width="{w:.0f}" height="32" role="img" aria-label="{text.capitalize()}"><defs><linearGradient id="b" x1="0" x2="1"><stop offset="0" stop-color="#8a1a02"/>'
            f'<stop offset=".5" stop-color="#b84406"/><stop offset="1" stop-color="#5a1604"/></linearGradient></defs><rect x="1" y="1" width="{w - 2:.0f}" height="30" rx="8" fill="url(#b)" stroke="#ffb53a" stroke-width="1.5"/>'
            + word(text, w / 2, 16 - 7 * s, s, stroke='#fff6c8', stroke_width=1.9) + '</svg>')

out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'docs', 'images')
os.makedirs(out, exist_ok=True)
for n, t in (('banner.svg', picture(1200, 360, 7, 'ALTER ECHO', 'UNOFFICIAL PC PORT', '')),
             ('social_preview.svg', picture(1280, 640, 7, 'ALTER ECHO', 'UNOFFICIAL PC PORT', 'BRING YOUR OWN COPY OF THE GAME')),
             *((f'section_{k}.svg', section(k)) for k in EMBLEM),
             *((f'badge_{k}.svg', badge(v)) for k, v in (('windows', 'WINDOWS 10 11'), ('directx', 'DIRECTX 11 12'), ('vulkan', 'VULKAN'), ('4k', '4K')))):
    with open(os.path.join(out, n), 'w', encoding='utf-8', newline='\n') as f:
        f.write(t + '\n')
