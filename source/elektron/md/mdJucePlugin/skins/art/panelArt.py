#!/usr/bin/env python3
"""Draws the pictures of the MD and MM panels: caps, sound wheel, keys, LEDs, screws, metal grain, shadows and glass.

One light, from above and a little to the left, for all of them.

	S=../../../../framework/juce/jucePluginData
	node panelLayout.js ../mdDefault/mdDefault.rml md.json $S/tus_juceskin.rcss $S/elektron_panel.rcss ../mdDefault/mdDefault.rcss
	node panelLayout.js ../mmSfx60/mmSfx60.rml mm.json $S/tus_juceskin.rcss $S/elektron_panel.rcss ../mmSfx60/mmSfx60.rcss
	python3 panelArt.py md.json mm.json

Run it again after moving a control: the shadows are one picture for the whole panel. A box-shadow for each control
shows its square on the software renderer.
"""
import json
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

SKINS = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
SHARED = os.path.join(SKINS, '../../../../framework/juce/jucePluginData')
SAMPLES = 4  # each way, for each pixel
LIGHT_X, LIGHT_Y = -.36, -.93


def colour(text):
	return np.array([int(text[i:i + 2], 16) for i in (0, 2, 4)], float)


def mix(a, b, t):
	return a + (b - a) * np.clip(t, 0, 1)[..., None]


def field(size, span):
	"""Coordinates of a square picture, from -span to span."""
	n = size * SAMPLES
	y, x = ((np.mgrid[0:n, 0:n] + .5) / n * 2 - 1) * span
	return x, y, n / (2 * span)


def toImage(rgb, alpha):
	"""Averages the samples of each pixel."""
	h, w = alpha.shape
	rgb = np.broadcast_to(rgb, (h, w, 3))
	im = np.dstack([rgb * alpha[..., None], alpha * 255])
	im = im.reshape(h // SAMPLES, SAMPLES, w // SAMPLES, SAMPLES, 4).mean((1, 3))
	im[..., :3] /= np.maximum(im[..., 3:] / 255, 1e-4)
	return Image.fromarray(np.clip(im + .5, 0, 255).astype(np.uint8), 'RGBA')


def cap(size, outer, face, dot=None, hollow=None):
	"""A knob's cap: a rounded side and a flat face, with a dot or a hollow for the finger at an angle in degrees."""
	x, y, scale = field(size, 1)
	inside = lambda d: np.clip(d * scale + .5, 0, 1)
	r = np.hypot(x, y)
	down = -(x * LIGHT_X + y * LIGHT_Y)
	side = mix(colour('17181d'), colour('74767f'), np.clip(-down / np.maximum(r, 1e-6), 0, 1) ** 1.4 * .95 + .12)
	col = mix(side, colour('0e0f12'), (r - outer + 3.2 / size) * scale)
	top = mix(colour('484a56'), colour('2b2d36'), down / face * .5 + .5)
	sheen = np.exp(-((x + .22 * face) / (.55 * face)) ** 2 - ((y + .62 * face) / (.34 * face)) ** 2)
	top = top + sheen[..., None] * np.array([13, 13, 15])
	crease = np.exp(-((r - face) * size / 2.24) ** 2) * .75
	col = mix(col, top, inside(face - r)) * (1 - crease[..., None])
	if dot is not None:
		d = np.hypot(x - np.sin(np.radians(dot)) * .645, y + np.cos(np.radians(dot)) * .645)
		col = mix(mix(col, colour('0c0d10'), inside(.085 - d) * .6), colour('f4f3ec'), inside(.06 - d))
	if hollow is not None:
		u, v, radius = x - np.sin(np.radians(hollow)) * .609, y + np.cos(np.radians(hollow)) * .609, .265
		d, down = np.hypot(u, v), -(u * LIGHT_X + v * LIGHT_Y)
		rim = mix(colour('6f717b'), colour('08090c'), -down / np.maximum(d, 1e-6) * .75 + .62)
		col = mix(col, rim, inside(radius - d))
		floor = mix(colour('0d0e12'), colour('3b3d48'), down / radius * .5 + .5)
		col = mix(col, floor, np.clip((radius * .9 - d) * scale / 2.5 + .5, 0, 1))
	return toImage(col, inside(outer - r))


def atlas(size, frames):
	im = Image.new('RGBA', (size * 8, size * ((len(frames) + 7) // 8)))
	for i, frame in enumerate(frames):
		im.paste(frame, (i % 8 * size, i // 8 * size))
	return im


def screw():
	x, y, scale = field(64, 1)
	r, down = np.hypot(x, y), -(x * LIGHT_X + y * LIGHT_Y)
	grey = np.where(r < .76, 176 - 45 * down, np.where(r < .93, 150 - 85 * down / np.maximum(r, 1e-6), 92))
	grey = grey * (1 - .35 * np.exp(-((r - .76) / .05) ** 2))
	return toImage(grey[..., None], np.clip((.98 - r) * scale, 0, 1))


def lens():
	"""An LED that is off, 10 dp wide, in greys: the skins colour it."""
	x, y, scale = field(40, 5)
	r, down = np.hypot(x, y), -(x * LIGHT_X + y * LIGHT_Y)
	glass = 228 - 6.5 * down + 70 * np.exp(-((x + 1.2) / 1.3) ** 2 - ((y + 1.7) / .9) ** 2)
	grey = np.where(r < 3.95, np.clip(glass, 0, 255), 120 - 30 * down / np.maximum(r, 1e-6))
	return toImage(grey[..., None], np.clip((5 - r) * scale + .5, 0, 1))


def glow(light, centre):
	"""An LED that is on, with the light it throws around, 26 dp wide."""
	x, y, scale = field(104, 13)
	r = np.hypot(x, y)
	inside = lambda d: np.clip(d * scale + .5, 0, 1)
	led = mix(light * .42, mix(light, centre, np.exp(-(r / 2.3) ** 2) * .85), inside(3.95 - r))
	t = np.clip((13 - r) / 8, 0, 1)
	return toImage(mix(light, led, inside(5 - r)), np.maximum(inside(5 - r), .62 * t ** 2.2 * (3 - 2 * t)))


def keyFace(top, upper, lower, bottom, side, hole=0):
	"""Light and shade over a key's own colour, for a nine-patch with corners of 16 pixels. A pressed key lies in the
	shadow of its hole's edge."""
	n = 128
	y, x = np.mgrid[0:n, 0:n].astype(float)
	v = upper + (lower - upper) * y / (n - 1)
	v += np.where(x < 3, side, 0) - np.where(n - 1 - x < 3, side * 1.4, 0)
	v += np.where(y < 3, top, np.where(y < 5, top * .35, 0))
	v -= np.where(n - 1 - y < 5, bottom * (1 - (n - 1 - y) / 6), 0)
	v -= hole * (np.exp(-y / 6) + .5 * np.exp(-x / 3.5) + .3 * np.exp(-(n - 1 - x) / 2))
	white = np.where(v[..., None] > 0, 255, 0).repeat(3, 2)
	face = np.dstack([white, np.clip(np.abs(v), 0, 1) * 255]).astype(np.uint8)
	# Its edges go on around it, as the software renderer reads a stretched patch from beyond them.
	return Image.fromarray(np.pad(face, ((16, 16), (16, 16), (0, 0)), 'edge'), 'RGBA')


def grain(shape, strength):
	"""Faint noise, light and dark."""
	v = np.random.default_rng(3).normal(size=(shape[0], shape[1]))
	v = .8 * v + .2 * (np.roll(v, 1, 1) + np.roll(v, -1, 1))
	return v / v.std() * strength


def shadows(size, controls, strength):
	"""How much light the shadows of (shape, x, y, w, h, layers) in dp leave, with 2 pixels for each dp."""
	w, h = size[0] * 2, size[1] * 2
	light = np.ones((h, w))
	groups = {}
	for shape, x, y, cw, ch, layers in controls:
		for layer in layers:
			groups.setdefault(layer, []).append((shape, x, y, cw, ch))
	for (drop, blur, opacity), shapes in groups.items():
		im = Image.new('L', (w, h), 0)
		draw = ImageDraw.Draw(im)
		for shape, x, y, cw, ch in shapes:
			box = [x * 2, (y + drop) * 2, (x + cw) * 2 - 1, (y + ch + drop) * 2 - 1]
			if shape == 'round':
				draw.ellipse(box, fill=255)
			else:
				draw.rounded_rectangle(box, 4, fill=255)
		light *= 1 - np.asarray(im.filter(ImageFilter.GaussianBlur(blur * 2)), float) / 255 * opacity * strength
	return light


def faceplate(metal, slope, noise, light):
	"""The panel's metal, lighter at the top than at the bottom by a slope, with its noise and the shadows on it."""
	h = light.shape[0]
	y = (1 - 2 * np.arange(h) / h)[:, None, None]
	col = metal + np.where(y > 0, 255 - metal, metal) * y * slope
	return Image.fromarray(np.clip((col + noise[..., None]) * light[..., None] + .5, 0, 255).astype(np.uint8))


def blend(layers):
	"""One picture of (colour, opacity) layers, from the bottom up, dithered as their slopes are so faint."""
	h, w = layers[0][1].shape
	rgb, alpha = np.zeros((h, w, 3)), np.zeros((h, w))
	for light, a in layers:
		a = np.clip(a, 0, 1)
		rgb = np.asarray(light, float) * a[..., None] + rgb * (1 - a[..., None])
		alpha = a + alpha * (1 - a)
	rgb = rgb / np.maximum(alpha, 1e-6)[..., None]
	dither = np.random.default_rng(2).random((h, w))
	return Image.fromarray(np.dstack([rgb, np.floor(alpha * 255 + dither)]).clip(0, 255).astype(np.uint8), 'RGBA')


def reflection(x, y, panel, lcd):
	"""Two slanted bands of a window, that fade downwards. The panel's go on over the display."""
	def smooth(a, b, v):
		t = np.clip((v - a) / (b - a), 0, 1)
		return t * t * (3 - 2 * t)

	u = x - lcd[0] + (y - lcd[1]) * .55
	bands = smooth(70, 75, u) * (1 - smooth(170, 175, u)) + .55 * smooth(184, 188, u) * (1 - smooth(209, 212, u))
	return (1 - smooth(-panel[1] * .2, panel[1] * .85, y)) * bands


def grid(w, h):
	y, x = (np.mgrid[0:h * 2, 0:w * 2] + .5) / 2
	return x, y


def screen(panel, lcd, light, glare, shine, lit=None):
	"""Over the black panel and under the display: any shadows there, the display's glow and the reflection."""
	x, y = grid(*panel)
	d = np.hypot(np.maximum(np.maximum(lcd[0] - x, x - lcd[0] - lcd[2]), 0),
		np.maximum(np.maximum(lcd[1] - y, y - lcd[1] - lcd[3]), 0))
	edge = np.where(y < 1, .16, 0) + np.where(panel[1] - y < 1, .05, 0)
	shade = [((0, 0, 0), 1 - lit)] if lit is not None else []
	return blend(shade + [(light, glare * (.62 * np.exp(-d / 7) + .38 * np.exp(-d / 26))),
		((235, 240, 255), shine * (reflection(x, y, panel, lcd) + .45 * np.exp(-y / 40)) + edge)])


def glass(panel, lcd, border, light):
	"""Over the display: its frame's shade, the backlight's uneven light and the reflection."""
	x, y = grid(lcd[2], lcd[3])
	w, h = lcd[2] - 2 * border, lcd[3] - 2 * border
	u, v = x - border, y - border
	inside = ((u > 0) & (u < w) & (v > 0) & (v < h)).astype(float)
	shade = .42 * (np.exp(-v / 2.6) + .55 * np.exp(-u / 2.2) + .35 * np.exp(-(w - u) / 2.2) + .18 * np.exp(-(h - v) / 2))
	shade += .13 * (.55 * (u / w * 2 - 1) ** 2 + .45 * (v / h * 2 - 1) ** 2) ** 1.6
	frame = 1 - inside
	dark = shade * inside + frame * (np.where(y < border, .3, 0) + np.where(x < border, .12, 0))
	warm = .10 * np.exp(-((u / w - .5) / .38) ** 2 - ((v / h - .46) / .42) ** 2)
	shine = .095 * reflection(x + lcd[0], y + lcd[1], panel, lcd) * inside + frame * np.where(v > h, .14, 0)
	return blend([((0, 0, 0), dark), (light, warm * inside), ((255, 255, 255), shine)])


# Under each kind of control: how far down, how soft and how dark.
KEY = ((1.2, .8, .5), (3, 2.6, .3))
KNOB = ((1.5, 1.2, .5), (6, 5, .42))
WHEEL = ((2, 1.6, .45), (7, 7, .36))
SMALL = ((.8, .6, .35),)


def controls(layout):
	with open(layout) as f:
		for c in json.load(f):
			x, y, w, h = c['x'], c['y'], c['w'], c['h']
			if c['tag'] == 'button':
				yield 'key', x, y, w, h, KEY
			elif c['tag'] == 'knob':
				edge = .8 if w < 100 else 2.5
				yield 'round', x + edge, y + edge, w - 2 * edge, h - 2 * edge, KNOB if w < 100 else WHEEL
			elif 'mmDarkPageDot' not in c['classes']:
				yield 'round', x, y, w, h, SMALL


def sideways(text):
	"""White letters that run downwards, for a tab of 12 x 29 dp: the software renderer cannot turn text."""
	k = 16
	font = ImageFont.truetype(os.path.join(SHARED, 'Roboto-VariableFont_wdth_wght.ttf'), 7 * k)
	font.set_variation_by_axes([700 if axis['name'] == b'Weight' else axis['default'] for axis in font.get_variation_axes()])
	im = Image.new('L', (29 * k, 12 * k), 0)
	draw = ImageDraw.Draw(im)
	gap = .4 * k
	x = (im.width - sum(font.getlength(c) for c in text) - gap * (len(text) - 1)) / 2
	_, top, _, bottom = font.getbbox('E')
	for c in text:
		draw.text((x, (im.height - top - bottom) / 2), c, fill=255, font=font)
		x += font.getlength(c) + gap
	alpha = im.rotate(-90, expand=True).resize((48, 116), Image.LANCZOS)
	white = Image.new('RGBA', alpha.size, (255, 255, 255, 0))
	white.putalpha(alpha)
	return white


def main():
	def save(im, folder, name):
		im.save(os.path.join(folder, name), optimize=True)

	md, mm = os.path.join(SKINS, 'mdDefault'), os.path.join(SKINS, 'mmSfx60')
	save(cap(96, .965, .8), SHARED, 'elektronKnobBlankAtlas.png')
	save(atlas(96, [cap(96, .965, .8, dot=-135 + 270 * i / 47) for i in range(48)]), SHARED, 'elektronMasterKnobAtlas.png')
	save(atlas(384, [cap(384, .97, .915, hollow=7.5 * i) for i in range(48)]), md, 'mdSoundWheel.png')
	save(screw(), md, 'mdScrew.png')
	save(screw(), mm, 'mmScrew.png')
	save(sideways('LFO'), md, 'mdLfoText.png')
	save(sideways('MUTE'), mm, 'mmMuteText.png')
	save(lens(), SHARED, 'elektronLedLens.png')

	leds = Image.new('RGBA', (312, 104))
	for i, (light, centre) in enumerate((('ff5a34', 'ffd9b8'), ('93d44e', 'efffcc'), ('f2c63a', 'fff4c4'))):
		leds.paste(glow(colour(light), colour(centre)), (i * 104, 0))
	save(leds, SHARED, 'elektronLedGlowAtlas.png')

	keys = Image.new('RGBA', (640, 160))
	for i, key in enumerate(((.30, .085, -.10, .42, .07), (.85, .22, -.09, .26, .12), (.38, .12, -.10, .34, .08))):
		keys.paste(keyFace(*key), (i * 160, 0))
	keys.paste(keyFace(0, -.10, .02, 0, 0, hole=.72), (480, 0))
	save(keys, SHARED, 'elektronKeyFaceAtlas.png')
	small = 1 - shadows((60, 32), [('key', 8, 14, 44, 15, ((1.2, .8, .5), (2, 1.6, .3)))], 1.2)
	save(blend([((0, 0, 0), small)]), SHARED, 'elektronBoardKeyShadow.png')

	# One opaque picture for each faceplate, as the software renderer paints it all again for every LED that changes.
	# Inside its border of 2 dp.
	black = []
	for folder, name, layout, metal in ((md, 'md', sys.argv[1], 'd0d1cc'), (mm, 'mm', sys.argv[2], 'd4d5d0')):
		for suffix, base, slope, strength, noise in (('', colour(metal), .07, 1, 3), ('Dark', colour('1d1f23'), .035, 1.5, 2)):
			light = shadows((1100, 570), list(controls(layout)), strength)
			black.append(light[70:622, 302:1642])
			plate = faceplate(base, slope, grain(light.shape, noise), light)
			plate.crop((4, 4, 2196, 1136)).save(os.path.join(folder, name + 'Panel' + suffix + '.jpg'), quality=96, subsampling=0,
				optimize=True)

	# The black panels and, in them, the displays.
	mdPanel, mdLcd = (323, 275), (48, 91, 228, 124)
	mmPanel, mmLcd = (670, 276), (28, 93, 228, 124)
	save(screen(mdPanel, mdLcd, (255, 84, 44), .22, .05), md, 'mdScreenLight.png')
	save(screen(mdPanel, mdLcd, (255, 84, 44), .28, .04), md, 'mdScreenLightDark.png')
	save(glass(mdPanel, mdLcd, 3, (255, 190, 120)), md, 'mdLcdGlass.png')
	save(screen(mmPanel, mmLcd, (196, 214, 186), .16, .05, black[2]), mm, 'mmScreenLight.png')
	save(screen(mmPanel, mmLcd, (196, 214, 186), .20, .04, black[3]), mm, 'mmScreenLightDark.png')
	save(glass(mmPanel, mmLcd, 4, (250, 255, 235)), mm, 'mmLcdGlass.png')


main()
