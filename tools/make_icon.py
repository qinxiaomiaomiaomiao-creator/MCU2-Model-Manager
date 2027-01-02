#!/usr/bin/env python3
"""Draws the app icon in the manner of CarPlay's (same plate, sheen and shadow): assets/icon.svg and the two PNGs."""
import os, re, subprocess, tempfile
from PIL import Image

os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
src = open('../MCU2-CarPlay/assets/icon_carplay.svg').read()
plate = re.search(r'<clipPath id="cY4"><path d="([^"]+)"', src).group(1)
defs = '''
<linearGradient id="b" x1=".25" y1="0" x2=".75" y2="1"><stop offset="0" stop-color="#7fd0ff"/><stop offset=".55" stop-color="#3a8bf7"/><stop offset="1" stop-color="#1b48cf"/></linearGradient>
<radialGradient id="h" cx=".3" cy="0" r=".85"><stop offset="0" stop-color="#d9fbff" stop-opacity=".45"/><stop offset="1" stop-color="#d9fbff" stop-opacity="0"/></radialGradient>
<linearGradient id="r" x1=".15" y1="0" x2=".85" y2="1"><stop offset="0" stop-color="#fff" stop-opacity=".7"/><stop offset=".45" stop-color="#fff" stop-opacity=".05"/><stop offset="1" stop-color="#fff" stop-opacity=".35"/></linearGradient>
<linearGradient id="p" gradientUnits="userSpaceOnUse" x1="0" y1="-28" x2="0" y2="30"><stop offset="0" stop-color="#fff"/><stop offset="1" stop-color="#f1f3f7"/></linearGradient>
<filter id="f" filterUnits="userSpaceOnUse" x="-44" y="-44" width="88" height="88" color-interpolation-filters="sRGB"><feGaussianBlur in="SourceAlpha" stdDeviation="1.9" result="bl"/><feOffset in="bl" dy="1.8" result="o"/><feFlood flood-color="#06206e" flood-opacity=".42"/><feComposite in2="o" operator="in" result="shadow"/><feOffset in="SourceAlpha" dx=".35" dy=".75" result="i1"/><feComposite in="SourceAlpha" in2="i1" operator="out" result="e1"/><feFlood flood-color="#fff" flood-opacity=".7"/><feComposite in2="e1" operator="in" result="hi"/><feMerge><feMergeNode in="shadow"/><feMergeNode in="SourceGraphic"/><feMergeNode in="hi"/></feMerge></filter>'''
# The front of a car, windscreen and lamps cut out; under it the arrow that turns it around.
car = ('M-12.6,-26.5H12.6Q16.6,-26.5 18.2,-22.8L22.2,-13.2Q26.5,-11.4 26.5,-6V5.5Q26.5,8.6 23.6,8.6H22.8V9.8Q22.8,13.4 19.4,13.4H17.4Q14,13.4 14,9.8V8.6'
       'H-14V9.8Q-14,13.4 -17.4,13.4H-19.4Q-22.8,13.4 -22.8,9.8V8.6H-23.6Q-26.5,8.6 -26.5,5.5V-6Q-26.5,-11.4 -22.2,-13.2L-18.2,-22.8Q-16.6,-26.5 -12.6,-26.5Z'
       'M-11.4,-21.2Q-12.9,-21.2 -13.5,-19.8L-16,-13.7H16L13.5,-19.8Q12.9,-21.2 11.4,-21.2Z'
       'M-16.9,-6.2A3.7,3.7 0 1 0 -16.9,1.2A3.7,3.7 0 1 0 -16.9,-6.2ZM16.9,-6.2A3.7,3.7 0 1 0 16.9,1.2A3.7,3.7 0 1 0 16.9,-6.2Z')
turn = '<path d="M-26,18.5Q-14,28.6 6,27.6" fill="none" stroke="url(#p)" stroke-width="5.4" stroke-linecap="round"/><path transform="translate(14.5 26.2) rotate(-13)" d="M-6,-5.6L6,0L-6,5.6Z" fill="url(#p)" stroke="url(#p)" stroke-width="3.6" stroke-linejoin="round"/>'
def svg(size, box):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="{-box} {-box} {2 * box} {2 * box}"><defs>{defs}<clipPath id="c"><path d="{plate}"/></clipPath></defs>'
            f'<path d="{plate}" fill="url(#b)"/><path d="{plate}" fill="url(#h)"/><g filter="url(#f)"><path fill-rule="evenodd" d="{car}" fill="url(#p)"/>{turn}</g>'
            f'<path d="{plate}" clip-path="url(#c)" fill="none" stroke="url(#r)" stroke-width="1.6"/></svg>')
open('assets/icon.svg', 'w').write(svg(180, 90) + '\n')
with tempfile.TemporaryDirectory() as t:
    for name, size, box in (('icon', 180, 90), ('loading', 96, 44)):
        open(f'{t}/i.html', 'w').write(f'<body style="margin:0;background:transparent">{svg(size, box)}')
        subprocess.run(['google-chrome', '--headless=new', '--no-sandbox', '--disable-gpu', '--hide-scrollbars', '--default-background-color=00000000', '--force-device-scale-factor=4',
                        f'--user-data-dir={t}/p', f'--window-size=600,600', f'--screenshot={t}/o.png', f'file://{t}/i.html'], check=True, capture_output=True, timeout=50)
        Image.open(f'{t}/o.png').convert('RGBA').crop((0, 0, size * 4, size * 4)).resize((size, size), Image.LANCZOS).save(f'webapp/tesla.apvizmodels/{name}_apvizmodels.png')
