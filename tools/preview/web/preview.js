import createModule from './jsonui-preview.js';
import { zipReader } from './zip.js';
const $ = id => document.getElementById(id);
const canvas = $('canvas');
const surface = document.createElement('canvas');
const ctx = surface.getContext('2d', { willReadFrequently: true });
const status = message => $('status').textContent = message;
const diag = message => $('diagnostics').textContent = String(message);
const module = await createModule({ canvas, printErr: console.warn });
const fs = module.FS;
const call = (name, returnType, args = [], values = []) => module.ccall(`jsonui_preview_${name}`, returnType, args, values);
const fail = () => {
    throw Error(call('error', 'string') || 'jsonui operation failed');
};
const bitmapCache = new Map();
const pending = new Map();
const downloads = new Map();
const fontFaces = new Map();
let manifest, assetPaths = new Set(), roots = [], definitions = [], playing = true, dirty = true, selected = '', busy = false;
let lastTime = 0, frame = null, upload = 0, uploadBytes = 0, serial = 0, bitmapFont = null;
const events = [];
const phaseNames = ['press', 'release', 'activate', 'cancel', 'focus', 'blur', 'text', 'scroll', 'change', 'hover enter', 'hover leave'];
function write(path, bytes) {
    if (!path.startsWith('/') || path.split('/').some(p => p === '..') || /[\\\0]/.test(path))
        throw Error('Unsafe pack path');
    fs.mkdirTree(path.slice(0, path.lastIndexOf('/')) || '/');
    fs.writeFile(path, bytes);
}
async function cachedFetch(url) {
    const cache = globalThis.caches ? await caches.open('jsonui-assets-v1') : null;
    const cached = cache && await cache.match(url);
    if (cached)
        return cached;
    const response = await fetch(url, { credentials: 'omit' });
    if (!response.ok)
        throw Error(`${response.status}: ${url}`);
    if (cache)
        await cache.put(url, response.clone()).catch(() => { });
    return response;
}
function invalidate() {
    call('invalidate', null);
    dirty = true;
}
async function vanillaFile(path) {
    if (!assetPaths.has(path))
        return false;
    if (downloads.has(path))
        return downloads.get(path);
    const task = (async () => {
        const url = `https://raw.githubusercontent.com/${manifest.repository}/${manifest.ref}/resource_pack/${path.split('/').map(encodeURIComponent).join('/')}`;
        const response = await cachedFetch(url);
        write(`/vanilla/${path}`, new Uint8Array(await response.arrayBuffer()));
        return true;
    })();
    downloads.set(path, task);
    try {
        return await task;
    }
    catch (e) {
        downloads.delete(path);
        throw e;
    }
}
async function downloadVanilla() {
    manifest = await (await fetch('assets-manifest.json')).json();
    if (!/^[a-f0-9]{40}$/.test(manifest.ref) || manifest.repository !== 'Mojang/bedrock-samples')
        throw Error('Invalid asset manifest');
    assetPaths = new Set(manifest.files);
    const wanted = manifest.files.filter(p => p.startsWith('ui/') || p.startsWith('font/') || p.startsWith('texts/') || p.startsWith('textures/ui/') && p.endsWith('.json'));
    let next = 0, done = 0, failed = 0;
    await Promise.all(Array.from({ length: 8 }, async () => {
        while (next < wanted.length) {
            const p = wanted[next++];
            try {
                await vanillaFile(p);
            }
            catch (e) {
                console.warn(e);
                ++failed;
            }
            status(`Vanilla UI and fonts: ${++done}/${wanted.length}`);
        }
    }));
    if (failed)
        diag(`${failed} asset downloads failed; missing definitions may result.`);
    roots = roots.filter(r => r != '/vanilla' && r != '/demo');
    roots.push('/vanilla');
    await loadFonts();
    load();
}
async function openFolder(files) {
    const pack = `/packs/${++serial}`;
    let total = 0;
    for (const f of files) {
        const parts = f.webkitRelativePath.split('/').slice(1);
        if (parts.length === 0 || parts.some(p => !p || p === '..' || p === '.') || f.size > 32 * 1024 * 1024)
            continue;
        total += f.size;
        if (total > 256 * 1024 * 1024)
            throw Error('Pack exceeds the 256 MiB preview limit');
        write(`${pack}/${parts.join('/')}`, new Uint8Array(await f.arrayBuffer()));
    }
    roots = roots.filter(r => r != '/demo');
    roots.unshift(pack);
    await loadFonts();
    load();
}
function load() {
    const result = call('load', 'string', ['string'], [JSON.stringify(roots)]);
    if (!result)
        fail();
    const parsed = JSON.parse(result);
    definitions = parsed.definitions;
    diag(parsed.diagnostics.join('\n'));
    filter();
    const target = definitions.includes(selected) ? selected : definitions.includes('demo.main') ? 'demo.main' : definitions.find(n => n.endsWith('.hud_screen')) || definitions[0];
    if (target)
        select(target);
    status(`${definitions.length} controls loaded`);
}
function filter() {
    const query = $('search').value.toLowerCase();
    $('controls').replaceChildren();
    for (const name of definitions.filter(n => n.toLowerCase().includes(query)).slice(0, 5000)) {
        const option = document.createElement('option');
        option.value = name;
        option.textContent = name;
        option.selected = name === selected;
        $('controls').append(option);
    }
}
function select(name) {
    if (!call('create', 'number', ['string'], [name]))
        fail();
    selected = name;
    $('controls').value = name;
    apply();
    dirty = true;
}
function apply() {
    const values = JSON.parse($('bindings').value);
    if (!call('bindings', 'number', ['string'], [JSON.stringify(values)]))
        fail();
    dirty = true;
}
async function image(path) {
    if (bitmapCache.has(path))
        return bitmapCache.get(path);
    if (pending.has(path))
        return pending.get(path);
    const promise = (async () => {
        const bytes = fs.readFile(path);
        if (path.endsWith('.tga'))
            return decodeTga(bytes);
        return createImageBitmap(new Blob([bytes], { type: 'image/png' }));
    })();
    pending.set(path, promise);
    try {
        const img = await promise;
        bitmapCache.set(path, img);
        dirty = true;
        return img;
    }
    catch (e) {
        console.warn(path, e);
        bitmapCache.set(path, null);
        return null;
    }
    finally {
        pending.delete(path);
    }
}
function decodeTga(bytes) {
    const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength), w = v.getUint16(12, true), h = v.getUint16(14, true), bpp = bytes[16] / 8;
    if (!w || !h || w * h > 16777216 || ![3, 4].includes(bpp) || bytes[1] || bytes[2] !== 2)
        throw Error('Unsupported TGA encoding');
    const pixels = new Uint8ClampedArray(w * h * 4);
    let at = 18 + bytes[0];
    for (let y = 0; y < h; ++y)
        for (let x = 0; x < w; ++x) {
            const o = ((bytes[17] & 32 ? y : h - 1 - y) * w + (bytes[17] & 16 ? w - 1 - x : x)) * 4;
            if (at + bpp > bytes.length)
                throw Error('Truncated TGA');
            pixels[o] = bytes[at + 2];
            pixels[o + 1] = bytes[at + 1];
            pixels[o + 2] = bytes[at];
            pixels[o + 3] = bpp === 4 ? bytes[at + 3] : 255;
            at += bpp;
        }
    return createImageBitmap(new ImageData(pixels, w, h));
}
async function missingTexture(ref) {
    if (!manifest || !ref || ref.includes('..') || ref.startsWith('#') || ref.startsWith('$') || pending.has(`remote:${ref}`))
        return;
    const key = `remote:${ref}`;
    const candidates = /\.(png|tga)$/i.test(ref) ? [ref] : [`${ref}.png`, `${ref}.tga`];
    const path = candidates.find(p => assetPaths.has(p));
    if (!path || downloads.has(path))
        return;
    const task = (async () => {
        await vanillaFile(path);
        await vanillaFile(path.replace(/\.[^.]+$/, '.json')).catch(() => {});
        invalidate();
    })();
    pending.set(key, task);
    try {
        await task;
    }
    catch (e) {
        console.warn(e);
    }
    finally {
        pending.delete(key);
    }
}
function findAsset(name) { for (const root of roots) {
    const path = `${root}/${name}`;
    if (fs.analyzePath(path).exists)
        return path;
} return null; }
async function loadFonts() {
    const files = [['MinecraftTen', 'font/MinecraftTen.ttf'], ['MinecraftSeven', 'font/MinecraftSeven.ttf'], ['MinecraftFive', 'font/MinecraftFive-Regular.ttf']];
    for (const [family, name] of files) {
        const path = findAsset(name);
        if (!path || fontFaces.get(family) === path)
            continue;
        try {
            const font = new FontFace(family, fs.readFile(path));
            await font.load();
            document.fonts.add(font);
            fontFaces.set(family, path);
        }
        catch (e) {
            console.warn(e);
        }
    }
    const path = findAsset('font/default8.png') || findAsset('font/ascii.png') || (fs.analyzePath('/font-cache/ascii.png').exists ? '/font-cache/ascii.png' : null);
    bitmapFont = path ? await image(path) : null;
    invalidate();
}
async function downloadFonts() {
    status('Looking up official Minecraft client assets...');
    const m = await (await cachedFetch('https://piston-meta.mojang.com/mc/game/version_manifest_v2.json')).json();
    const latest = m.versions.find(v => v.id === m.latest.release);
    const version = await (await cachedFetch(latest.url)).json();
    const client = version.downloads.client;
    if (client.size > 150 * 1024 * 1024)
        throw Error('Client download exceeds limit');
    status('Downloading client assets for fonts...');
    const data = new Uint8Array(await (await cachedFetch(client.url)).arrayBuffer());
    const digest = Array.from(new Uint8Array(await crypto.subtle.digest('SHA-1', data)), x => x.toString(16).padStart(2, '0')).join('');
    if (digest !== client.sha1)
        throw Error('Client download checksum mismatch');
    const zip = zipReader(data);
    for (const file of ['ascii.png', 'accented.png', 'nonlatin_european.png']) {
        const name = `assets/minecraft/textures/font/${file}`;
        if (zip.names.includes(name))
            write(`/font-cache/${file}`, await zip.read(name));
    }
    const unicode = zip.names.find(n => n.includes('font/unifont_all_no_pua') && n.endsWith('.zip'));
    if (unicode) {
        const inner = zipReader(await zip.read(unicode));
        const hex = inner.names.find(n => n.endsWith('.hex'));
        if (hex)
            write('/font-cache/unifont.hex', await inner.read(hex));
    }
    await loadFonts();
    status('Minecraft font assets downloaded; using browser fallback for unsupported glyphs');
}
function fontFamily(font) {
    const families = [
        'monospace',
        'MinecraftTen, monospace',
        'MinecraftSeven, monospace',
        'MinecraftFive, monospace'
    ];
    return families[font] || 'monospace';
}
function bitmapEligible(text, font) {
    return font === 0 && bitmapFont && /^[\x20-\x7e]*$/.test(text);
}
module.measureUiText = (text, scale, font) => {
    if (bitmapEligible(text, font))
        return text.length * 6 * scale;
    ctx.font = `${(font === 1 ? 10 : 8) * scale}px ${fontFamily(font)}`;
    return ctx.measureText(text).width;
};

function rgb(color) {
    const c = Array.isArray(color) ? color : [1, 1, 1, 1];
    return c.slice(0, 3).map(x => Math.round(Math.max(0, Math.min(1, x)) * 255));
}

function text(node) {
    const p = node.properties, [x, y, w, h] = node.bounds;
    const font = /ten/i.test(p.font_type) ? 1 : /seven/i.test(p.font_type) ? 2 : /five/i.test(p.font_type) ? 3 : 0;
    const scale = (p.font_scale_factor || 1) * ({ small: .5, large: 2, extra_large: 4 }[p.font_size] || 1);
    const lh = (font === 1 ? 11 : 9) * scale;
    const lines = node.lines?.length ? node.lines : String(node.text || '').split('\n');
    let top = p.text_alignment === 'center' || p.text_alignment === 'right' ? y : y;
    if (p.text_vertical_alignment === 'center')
        top += (h - lh * lines.length) / 2;
    else if (p.text_vertical_alignment === 'bottom')
        top += h - lh * lines.length;
    ctx.font = `${(font === 1 ? 10 : 8) * scale}px ${fontFamily(font)}`;
    ctx.textBaseline = 'top';
    ctx.fillStyle = `rgb(${rgb(p.color).join(',')})`;
    for (let i = 0; i < lines.length; ++i) {
        const line = lines[i];
        const width = module.measureUiText(line, scale, font);
        let left = x;
        if (p.text_alignment === 'center')
            left += (w - width) / 2;
        else if (p.text_alignment === 'right')
            left += w - width;
        if (bitmapEligible(line, font)) {
            const gw = bitmapFont.width / 16, gh = bitmapFont.height / 16;
            for (const char of line) {
                const code = char.charCodeAt(0);
                if (char !== ' ')
                    ctx.drawImage(bitmapFont, (code % 16) * gw, Math.floor(code / 16) * gh, gw, gh, left, top + i * lh, 8 * scale, 8 * scale);
                left += 6 * scale;
            }
        }
        else {
            if (p.shadow) {
                ctx.fillStyle = '#222';
                ctx.fillText(line, left + scale, top + i * lh + scale);
                ctx.fillStyle = `rgb(${rgb(p.color).join(',')})`;
            }
            ctx.fillText(line, left, top + i * lh);
        }
    }
}
const tintSurface = document.createElement('canvas'), tintCtx = tintSurface.getContext('2d');
function paint(scene, width, height, guiScale) {
    if (surface.width !== width || surface.height !== height) {
        surface.width = width;
        surface.height = height;
    }
    ctx.setTransform(guiScale, 0, 0, guiScale, 0, 0);
    ctx.globalAlpha = 1;
    ctx.fillStyle = '#23262d';
    ctx.fillRect(0, 0, width / guiScale, height / guiScale);
    ctx.imageSmoothingEnabled = false;
    for (const node of scene.draws) {
        const [cx, cy, cw, ch] = node.clip;
        if (cw <= 0 || ch <= 0)
            continue;
        const p = node.properties;
        ctx.save();
        ctx.beginPath();
        ctx.rect(cx, cy, cw, ch);
        ctx.clip();
        ctx.globalAlpha = Math.max(0, Math.min(1, node.alpha * (Array.isArray(p.color) ? p.color[3] ?? 1 : 1)));
        if (node.kind === 'label')
            text(node);
        else if (node.kind === 'image') {
            if (!node.file) {
                void missingTexture(node.texture);
                ctx.restore();
                continue;
            }
            if (!bitmapCache.has(node.file)) {
                void image(node.file);
                ctx.restore();
                continue;
            }
            const img = bitmapCache.get(node.file);
            if (img) {
                ctx.imageSmoothingEnabled = !!p.bilinear;
                let source = img;
                const color = rgb(p.color);
                if (color.some(c => c !== 255) || p.grayscale) {
                    tintSurface.width = img.width;
                    tintSurface.height = img.height;
                    tintCtx.filter = p.grayscale ? 'grayscale(1)' : 'none';
                    tintCtx.drawImage(img, 0, 0);
                    tintCtx.filter = 'none';
                    tintCtx.globalCompositeOperation = 'multiply';
                    tintCtx.fillStyle = `rgb(${color.join(',')})`;
                    tintCtx.fillRect(0, 0, img.width, img.height);
                    tintCtx.globalCompositeOperation = 'destination-in';
                    tintCtx.drawImage(img, 0, 0);
                    tintCtx.globalCompositeOperation = 'source-over';
                    source = tintSurface;
                }
                for (const q of node.quads || [])
                    ctx.drawImage(source, ...q.src, ...q.dst);
            }
        }
        ctx.restore();
    }
    const pixels = ctx.getImageData(0, 0, width, height).data;
    if (uploadBytes !== pixels.length) {
        if (upload)
            module._free(upload);
        upload = module._malloc(pixels.length);
        uploadBytes = pixels.length;
    }
    if (!upload)
        throw Error('Cannot allocate preview framebuffer');
    module.HEAPU8.set(pixels, upload);
    if (!call('present', 'number', ['number', 'number', 'number', 'number'], [width, height, upload, pixels.length])) {
        status('Conduit could not present a frame; retrying');
        dirty = true;
    }
}
function tick(now) {
    requestAnimationFrame(tick);
    const dt = lastTime ? Math.min(.1, (now - lastTime) / 1000) : 0;
    lastTime = now;
    if (!selected || busy)
        return;
    if (!dirty && (!playing || !frame?.animating))
        return;
    dirty = false;
    try {
        const width = Math.max(64, Math.min(4096, Number($('width').value) || 960)), height = Math.max(64, Math.min(4096, Number($('height').value) || 540)), scale = Number($('scale').value) || 1;
        const raw = call('frame', 'string', ['number', 'number', 'number'], [width / scale, height / scale, playing ? dt : 0]);
        if (!raw)
            fail();
        frame = JSON.parse(raw);
        paint(frame, width, height, scale);
        if (frame.missing.length)
            diag('Missing definitions:\n' + frame.missing.slice(0, 60).join('\n'));
    }
    catch (e) {
        diag(e.message);
    }
}
function inputResult(raw) {
    if (!raw)
        return;
    const batch = JSON.parse(raw);
    if (!batch.length)
        return;
    for (const event of batch) {
        const change = event.property ? ` ${event.property} = ${JSON.stringify(event.value)}` : '';
        events.push(`${phaseNames[event.phase]} ${event.path} ${event.action || ''}${change}`);
    }
    if (events.length > 60)
        events.splice(0, events.length - 60);
    $('events').textContent = events.join('\n');
    dirty = true;
}
function point(event) {
    const rect = canvas.getBoundingClientRect();
    const scale = Number($('scale').value) || 1;
    return [(event.clientX - rect.left) * canvas.width / rect.width / scale,
        (event.clientY - rect.top) * canvas.height / rect.height / scale];
}
const editor = $('text-input');
let composing = false;
function syncTextFocus() {
    if (call('text_focus', 'number')) {
        if (document.activeElement !== editor)
            editor.focus({ preventScroll: true });
    }
    else if (document.activeElement === editor) {
        canvas.focus({ preventScroll: true });
    }
}
for (const [name, phase] of [['pointerdown', 0], ['pointerup', 1], ['pointercancel', 2],
    ['pointermove', 3], ['pointerleave', 4]]) {
    canvas.addEventListener(name, event => {
        if (busy || !selected)
            return;
        if (phase === 0) {
            canvas.focus({ preventScroll: true });
            canvas.setPointerCapture(event.pointerId);
        }
        inputResult(call('pointer', 'string', ['number', 'number', 'number', 'number'], [phase, event.pointerId, ...point(event)]));
        if (phase === 0 || phase === 1)
            syncTextFocus();
    });
}
canvas.addEventListener('lostpointercapture', event => {
    inputResult(call('pointer', 'string', ['number', 'number', 'number', 'number'], [2, event.pointerId, ...point(event)]));
});
function key(event) {
    if (busy || !selected || event.isComposing || composing)
        return;
    const editing = document.activeElement === editor;
    if (editing && event.key === 'Backspace') {
        event.preventDefault();
        inputResult(call('key', 'string', ['number'], [7]));
        return;
    }
    if (editing && event.key !== 'Tab' && event.key !== 'Enter')
        return;
    const action = { ArrowLeft: 0, ArrowRight: 1, ArrowUp: 2, ArrowDown: 3,
        Tab: event.shiftKey ? 5 : 4, Enter: 6, ' ': 6 }[event.key];
    if (action !== undefined) {
        event.preventDefault();
        inputResult(call('key', 'string', ['number'], [action]));
        syncTextFocus();
    }
}
canvas.addEventListener('keydown', key);
editor.addEventListener('keydown', key);
function commitText() {
    if (!editor.value)
        return;
    inputResult(call('text', 'string', ['string'], [editor.value]));
    editor.value = '';
}
editor.addEventListener('compositionstart', () => {
    composing = true;
});
editor.addEventListener('compositionend', () => {
    composing = false;
    commitText();
});
editor.addEventListener('input', event => {
    if (!event.isComposing && !composing)
        commitText();
});
canvas.addEventListener('wheel', event => {
    if (busy || !selected)
        return;
    event.preventDefault();
    inputResult(call('scroll', 'string', ['number', 'number', 'number'], [...point(event), event.deltaY / 10]));
}, { passive: false });
async function run(task) {
    if (busy)
        return;
    busy = true;
    try {
        await task();
    } catch (e) {
        status('Error');
        diag(e.message);
        console.error(e);
    } finally {
        busy = false;
        dirty = true;
    }
}

$('vanilla').onclick = () => run(downloadVanilla);
$('fonts').onclick = () => run(downloadFonts);
$('folder').onchange = e => run(() => openFolder(e.target.files));
$('demo').onclick = () => run(async () => {
    roots = ['/demo'];
    load();
});
$('search').oninput = filter;
$('controls').onchange = e => {
    try {
        select(e.target.value);
    } catch (err) {
        diag(err.message);
    }
};
$('apply').onclick = () => {
    try {
        apply();
    } catch (e) {
        diag(e.message);
    }
};
$('play').onclick = () => {
    playing = !playing;
    $('play').textContent = playing ? 'Pause' : 'Play';
    dirty = true;
};
for (const id of ['width', 'height', 'scale'])
    $(id).onchange = () => dirty = true;
roots = ['/demo'];
load();
requestAnimationFrame(tick);
