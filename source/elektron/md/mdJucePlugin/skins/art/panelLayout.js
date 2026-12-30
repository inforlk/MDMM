// Writes where a panel's controls are, for panelArt.py to draw their shadows. Chromium lays the skin out as RmlUi does.
// node panelLayout.js skin.rml layout.json sheet.rcss...
const { chromium } = require('playwright'), fs = require('fs');

(async () =>
{
	const [, , rml, out, ...sheets] = process.argv;
	const px = text => text.replace(/(\d)dp/g, '$1px');
	const css = sheets.map(f => px(fs.readFileSync(f, 'utf8')).replace(/@spritesheet[^}]*}/g, '').replace(/decorator[^;]*;/g, ''));
	const html = px(fs.readFileSync(rml, 'utf8')).replace(/<link[^>]*>/g, '')
		.replace(/<(div|knob|button)([^>]*)\/>/g, '<$1$2></$1>').replace('<rml>', '<html>').replace('</rml>', '</html>')
		.replace('</head>', '<style>div, knob { display: block } button { padding: 0; margin: 0; font: inherit }'
			+ css.join('\n') + 'body { margin: 0 }</style></head>');
	const browser = await chromium.launch(), page = await browser.newPage({ viewport: { width: 1100, height: 570 } });
	await page.setContent(html);
	fs.writeFileSync(out, JSON.stringify(await page.evaluate(() =>
		[...document.querySelectorAll('button, knob, .elektronLed, .mdScrew, .mmScrew')].map(e =>
		{
			const r = e.getBoundingClientRect();
			return { tag: e.tagName.toLowerCase(), classes: e.className.split(' '), x: r.x, y: r.y, w: r.width, h: r.height };
		}))));
	await browser.close();
})();
