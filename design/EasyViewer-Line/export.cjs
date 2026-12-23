// Optional macOS export for the icon study only. Run with Node.js and sharp.
const fs = require('node:fs');
const path = require('node:path');
const { execFileSync } = require('node:child_process');
const sharp = require('sharp');

async function exportIcons(out) {
  for (const folder of ['PNG', 'ICNS', 'iconsets']) {
    fs.mkdirSync(path.join(out, folder), { recursive: true });
  }
  const sources = path.join(__dirname, 'SVG');
  for (const file of fs.readdirSync(sources).filter(f => f.endsWith('.svg')).sort()) {
    const name = path.basename(file, '.svg');
    const svg = fs.readFileSync(path.join(sources, file), 'utf8');
    const small = svg.replace('id="regular"', 'id="regular" display="none"')
                     .replace('id="compact" display="none"', 'id="compact"');
    const set = path.join(out, 'iconsets', name + '.iconset');
    fs.mkdirSync(set, { recursive: true });
    const master = await sharp(Buffer.from(svg), { density: 144 }).resize(1024).png().toBuffer();
    const compact = await sharp(Buffer.from(small)).resize(256).png().toBuffer();
    fs.writeFileSync(path.join(out, 'PNG', name + '.png'), master);
    for (const side of [16, 32, 128, 256, 512]) {
      for (const scale of [1, 2]) {
        const pixels = side * scale;
        const suffix = scale === 2 ? '@2x' : '';
        const filename = 'icon_' + side + 'x' + side + suffix + '.png';
        const png = pixels === 1024 ? master : await sharp(pixels <= 32 ? compact : master)
          .resize(pixels).png().toBuffer();
        fs.writeFileSync(path.join(set, filename), png);
      }
    }
    if (process.argv.includes('--iconsets-only')) continue;
    const icns = path.join(out, 'ICNS', name + '.icns');
    execFileSync('/usr/bin/iconutil', ['-c', 'icns', '-o', icns, set]);
    console.log(name);
  }
}

if (!process.argv[2]) throw new Error('Specify an output directory for PNG, ICNS and iconsets.');
exportIcons(process.argv[2]).catch(error => { console.error(error); process.exitCode = 1; });
