import { zipReader } from './zip.js';
import { createEditor } from './editor.js';
import { MinecraftFonts, fontKind } from './fonts.js';
import { createMonacoEditor } from './monaco-editor.js';
import { packEntries, validRelative, previewRaster, caseIndex, casePath } from './pack-import.js';
import { hostPayload } from './preview-data.js';
import { createWasmBridge } from './wasm-bridge.js';
const $ = id => document.getElementById(id);
const canvas = $('canvas');
const surface = $('surface');
const stage = $('stage');
const touchDevice = matchMedia('(pointer: coarse)').matches;
const nativeEditor = touchDevice;
const lowMemoryDevice = touchDevice || (navigator.deviceMemory && navigator.deviceMemory <= 4);
const ctx = surface.getContext('2d', { willReadFrequently: true });
const status = message => $('status').textContent = message;
const diag = message => $('diagnostics').textContent = String(message);
let module, fs, bridge;
let engineStopped = true, engineStarting = true;
let engineError = 'WebAssembly is starting';
const call = (...args) => {
    if (engineStopped || !bridge) throw Error(engineError);
    return bridge(...args);
};
function setAssetControls(enabled) {
    for (const id of ['asset-retry', 'font-files', 'texture-files', 'folder', 'archive', 'vanilla', 'fonts', 'demo'])
        $(id).disabled = !enabled;
}
function stopEngine(error) {
    engineStopped = true;
    engineStarting = false;
    engineError = error?.message || String(error);
    runtimeError = engineError;
    playing = false;
    dirty = false;
    setAssetControls(false);
    setCompileState(engineError, 'error');
    status('Engine unavailable · source is still editable');
    assetStatus('Engine unavailable · download edits before reloading');
    $('empty').textContent = `${engineError} Download your source before reloading the page.`;
    $('empty').hidden = false;
    setRenderer('software', 'Engine unavailable');
    updateDiagnostics();
    console.error('JSON UI engine:', error);
}
const fail = () => {
    throw Error(call('error', 'string') || 'jsonui operation failed');
};
const bitmapCache = new Map();
const pending = new Map();
const downloads = new Map();
const fontFaces = new Map();
const fontPages = new Map();
const minecraftFonts = new MinecraftFonts(requestFontPage);
let fontFallbackTask;
let fontRefreshQueue = Promise.resolve();
let fontGeneration = 0;
let manifest, assetPaths = new Set(), assetCase = new Map(), roots = [], definitionRoots = [], definitions = [];
let playing = true, dirty = true, selected = '', busy = false;
let indexTask, fontTask, vanillaTask;
const uiFiles = new Map();
let virtualWidth = 960, virtualHeight = 540;
const localTextures = new Set();
let lastDpr = window.devicePixelRatio || 1;
let lastTime = 0, frame = null, serial = 0;
let documentName = 'New document', sourceDirty = false, compileTimer = 0, compileError = '', runtimeError = '';
let packDiagnostics = [], rendererFailures = 0, conduitAvailable = !lowMemoryDevice;
let manuallySelected = '';
let currentNamespace = '';
let pendingPixels = null;
const remoteFailures = new Set();
const packNames = new Map([['/demo', 'Example'], ['/vanilla', 'Vanilla'], ['/custom', 'Custom textures']]);
const assetStatus = message => $('asset-state').textContent = message;
let sourceEditor = createEditor({
    textarea: $('source'),
    highlight: $('highlight'),
    lines: $('line-numbers'),
    cursor: $('cursor-position'),
    native: nativeEditor,
    onChange: () => {
        sourceDirty = true;
        scheduleCompile();
    }
});
function copyUiPixels(destination) {
    if (!pendingPixels || destination.byteLength !== pendingPixels.byteLength)
        return false;
    destination.set(pendingPixels);
    return true;
}
const events = [];
const phaseNames = ['press', 'release', 'activate', 'cancel', 'focus', 'blur', 'text', 'scroll', 'change', 'hover enter', 'hover leave'];
function write(path, bytes) {
    if (!path.startsWith('/') || path.split('/').some(p => p === '..') || /[\\\0]/.test(path))
        throw Error('Unsafe pack path');
    fs.mkdirTree(path.slice(0, path.lastIndexOf('/')) || '/');
    fs.writeFile(path, bytes);
}
async function cachedFetch(url) {
    const cache = globalThis.caches ? await caches.open('jsonui-assets-v1').catch(() => null) : null;
    const cached = cache && await cache.match(url).catch(() => null);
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
    if (engineStopped) return;
    call('invalidate', null);
    dirty = true;
}
async function vanillaFile(path) {
    path = casePath(assetPaths, assetCase, path);
    if (!path)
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
async function ensureAssetIndex() {
    if (manifest)
        return manifest;
    if (!indexTask) {
        indexTask = (async () => {
            const response = await fetch('assets-manifest.json');
            if (!response.ok)
                throw Error('Minecraft asset index is unavailable');
            const index = await response.json();
            if (!/^[a-f0-9]{40}$/.test(index.ref) || index.repository !== 'Mojang/bedrock-samples' || !Array.isArray(index.files))
                throw Error('Invalid asset manifest');
            assetPaths = new Set(index.files.filter(path => typeof path === 'string' && validRelative(path)));
            assetCase = caseIndex(assetPaths);
            manifest = index;
            remoteFailures.clear();
            filterTextures();
            invalidate();
            return manifest;
        })().catch(error => {
            indexTask = undefined;
            throw error;
        });
    }
    return indexTask;
}

async function fetchVanillaFiles(wanted, progress) {
    let next = 0, done = 0, failed = 0;
    await Promise.all(Array.from({ length: Math.min(8, wanted.length) }, async () => {
        while (next < wanted.length) {
            const path = wanted[next++];
            try {
                await vanillaFile(path);
            } catch (error) {
                console.warn(error);
                ++failed;
            }
            progress(++done, wanted.length);
        }
    }));
    return failed;
}

async function prepareAssets() {
    if (!fontTask) {
        fontTask = (async () => {
            await ensureAssetIndex();
            const wanted = [...assetPaths].filter(path =>
                /^(?:texts\/(?:en_US|en_GB)\/font|font|fonts|textures\/font)\/[^/]+\.(?:ttf|otf|woff2)$/i.test(path) ||
                /^(?:texts\/(?:en_US|en_GB)\/font|font|fonts|textures\/font)\/(?:default8|glyph_00|ascii|ascii_sga)\.png$/i.test(path) ||
                path === 'texts/en_US.lang' || path === 'texts/en_GB.lang');
            const failed = await fetchVanillaFiles(wanted, (done, total) =>
                assetStatus(`Loading fonts and text: ${done}/${total}`));
            call('refresh_language', null);
            await loadFonts();
            if (!minecraftFonts.ready && !lowMemoryDevice) {
                assetStatus('Bedrock font unavailable · fetching Java bitmap fallback...');
                await downloadFonts().catch(error => {
                    packDiagnostics.push(`Minecraft font download failed: ${error.message}`);
                    updateDiagnostics();
                });
            }
            assetStatus(`${minecraftFonts.description} · textures loaded as needed`);
            if (failed || !minecraftFonts.ready)
                fontTask = undefined;
        })().catch(async error => {
            if (!minecraftFonts.ready && !lowMemoryDevice)
                await downloadFonts().catch(fontError => console.warn(fontError));
            assetStatus(`${minecraftFonts.description} · asset index unavailable`);
            console.warn(error);
            fontTask = undefined;
        });
    }
    return fontTask;
}

async function downloadVanilla() {
    if (!vanillaTask) {
        vanillaTask = (async () => {
            await ensureAssetIndex();
            const wanted = [...assetPaths].filter(path => path.startsWith('ui/') && path.endsWith('.json'));
            if (!wanted.length)
                throw Error('No vanilla UI definitions in the asset index');
            const failed = await fetchVanillaFiles(wanted, (done, total) =>
                status(`Loading vanilla UI templates: ${done}/${total}`));
            const available = wanted.filter(path => fs.analyzePath(`/vanilla/${path}`).exists);
            if (!available.length)
                throw Error('Vanilla UI templates could not be downloaded');
            uiFiles.set('/vanilla', available);
            if (!definitionRoots.includes('/vanilla'))
                definitionRoots.push('/vanilla');
            load();
            if (failed) {
                packDiagnostics.push(`${failed} vanilla UI downloads failed. Use Reload or import your UI ZIP.`);
                updateDiagnostics();
            }
        })().finally(() => { vanillaTask = undefined; });
    }
    return vanillaTask;
}

let textureNames = [];
function textureReferences() {
    const references = new Set(localTextures);
    for (const path of assetPaths) {
        if (/^textures\/.*\.(png|tga)$/i.test(path))
            references.add(path.replace(/\.(png|tga)$/i, ''));
    }
    textureNames = [...references].sort();
    return textureNames;
}

function filterTextures() {
    const query = $('texture-search').value.trim().toLowerCase();
    const list = $('textures');
    const previous = list.value;
    const matches = textureReferences().filter(path => path.toLowerCase().includes(query)).sort();
    const shown = matches.slice(0, 2000);
    const fragment = document.createDocumentFragment();
    for (const path of shown) {
        const option = document.createElement('option');
        option.value = path;
        option.textContent = path;
        fragment.append(option);
    }
    list.replaceChildren(fragment);
    if (shown.includes(previous))
        list.value = previous;
    else if (shown.length)
        list.selectedIndex = 0;
    $('insert-texture').disabled = !list.value;
    $('texture-count').textContent = matches.length > shown.length ?
        `${shown.length} of ${matches.length} matches · refine search` : `${matches.length} textures`;
}

async function addTextures(files) {
    for (const file of files) {
        if (!validRelative(file.name) || file.name.includes('/') || !/\.(png|tga|json)$/i.test(file.name))
            continue;
        if (file.size > 32 * 1024 * 1024)
            throw Error(`Texture ${file.name} exceeds 32 MiB`);
        const path = `textures/custom/${file.name}`;
        const destination = `/custom/${path}`;
        write(destination, new Uint8Array(await file.arrayBuffer()));
        const cached = bitmapCache.get(destination);
        if (cached?.close)
            cached.close();
        bitmapCache.delete(destination);
        if (/\.(png|tga)$/i.test(path))
            localTextures.add(path.replace(/\.(png|tga)$/i, ''));
    }
    remoteFailures.clear();
    filterTextures();
    invalidate();
}

async function addPack(entries, name) {
    const pack = `/packs/${++serial}`;
    const files = packEntries(entries, name);
    if (!files.length)
        throw Error('No supported UI or resource-pack files found');
    let total = 0;
    let count = 0;
    const textures = [], documents = [];
    for (const entry of files) {
        const relative = entry.path;
        if (entry.size > 32 * 1024 * 1024)
            throw Error(`Pack file ${relative} exceeds 32 MiB`);
        if (Number.isFinite(entry.size) && total + entry.size > 256 * 1024 * 1024)
            throw Error('Pack exceeds the 256 MiB preview limit');
        const data = await entry.read();
        total += data.length;
        if (total > 256 * 1024 * 1024)
            throw Error('Pack exceeds the 256 MiB preview limit');
        write(`${pack}/${relative}`, data);
        if (/^ui\/.*\.json$/i.test(relative))
            documents.push(relative);
        if (/^textures\/.*\.(png|tga)$/i.test(relative))
            textures.push(relative.replace(/\.(png|tga)$/i, ''));
        if (++count % 50 === 0)
            status(`Importing ${name}: ${count}/${files.length} files`);
    }
    roots.splice(1, 0, pack);
    if (documents.length) {
        definitionRoots.unshift(pack);
        uiFiles.set(pack, documents.sort());
    }
    packNames.set(pack, name);
    try {
        load();
        await loadFonts();
        for (const texture of textures)
            localTextures.add(texture);
        remoteFailures.clear();
        filterTextures();
    } catch (error) {
        roots = roots.filter(root => root !== pack);
        definitionRoots = definitionRoots.filter(root => root !== pack);
        packNames.delete(pack);
        uiFiles.delete(pack);
        load();
        throw error;
    }
}

async function openFolder(files) {
    if (!files.length)
        return;
    const name = files[0].webkitRelativePath.split('/')[0] || 'Folder';
    const entries = Array.from(files, file => ({
        name: file.webkitRelativePath.split('/').slice(1).join('/'),
        size: file.size,
        read: async () => new Uint8Array(await file.arrayBuffer())
    }));
    await addPack(entries, name);
}

async function openArchive(file) {
    if (!file)
        return;
    if (file.size > 256 * 1024 * 1024)
        throw Error('Archive exceeds the 256 MiB preview limit');
    const zip = zipReader(new Uint8Array(await file.arrayBuffer()));
    await addPack(zip.names.filter(name => !name.endsWith('/')).map(name => ({
        name,
        size: zip.size(name),
        read: () => zip.read(name)
    })), file.name);
}

function setCompileState(message, state) {
    const el = $('compile-state');
    el.textContent = message;
    el.title = message;
    el.dataset.state = state;
}

function updateDiagnostics() {
    const messages = [];
    if (compileError)
        messages.push(`Editor: ${compileError}`);
    if (runtimeError)
        messages.push(`Renderer: ${runtimeError}`);
    if (frame?.missing?.length)
        messages.push('Missing definitions:\n' + frame.missing.slice(0, 60).join('\n'));
    if (frame?.unresolved?.length)
        messages.push('Unresolved variables:\n' + frame.unresolved.slice(0, 60).join('\n'));
    if (packDiagnostics.length)
        messages.push('Resource packs:\n' + packDiagnostics.slice(0, 40).join('\n'));
    if (remoteFailures.size)
        messages.push('Unavailable textures:\n' + [...remoteFailures].slice(0, 40).join('\n'));
    diag(messages.join('\n\n') || 'No errors.');
}

function setEntries(choices, name) {
    $('entry').replaceChildren(...choices.map(choice => {
        const option = document.createElement('option');
        option.value = choice;
        option.textContent = choice;
        return option;
    }));
    $('entry').value = name;
}

function compileDocument(preferred = '') {
    clearTimeout(compileTimer);
    if (engineStopped) {
        setCompileState(engineStarting ? 'Waiting for WebAssembly...' : engineError, engineStarting ? 'pending' : 'error');
        return false;
    }
    let raw;
    try {
        raw = call('compile', 'string', ['string', 'string', 'string', 'string'],
            [sourceEditor.value, preferred || manuallySelected, hostPayload($('bindings').value, $('host-profile').value), $('fragment-scope').value.trim()]);
    } catch (error) {
        compileError = error.message;
        setCompileState(compileError, 'error');
        updateDiagnostics();
        return false;
    }
    if (!raw) {
        compileError = call('error', 'string') || 'JSON UI compilation failed';
        setCompileState(compileError, 'error');
        updateDiagnostics();
        return false;
    }
    const result = JSON.parse(raw);
    if (currentNamespace !== result.namespace) manuallySelected = '';
    currentNamespace = result.namespace;
    selected = result.selected;
    if (manuallySelected && !result.definitions.includes(manuallySelected)) manuallySelected = '';
    $('fragment-scope').value = result.namespace;
    setEntries(result.definitions, selected);
    compileError = '';
    runtimeError = '';
    setCompileState(`Compiled ${selected}`, 'ok');
    $('empty').hidden = true;
    events.length = 0;
    $('events').textContent = '';
    dirty = true;
    updateDiagnostics();
    return true;
}

function scheduleCompile() {
    clearTimeout(compileTimer);
    if (engineStopped) {
        setCompileState(engineStarting ? 'Waiting for WebAssembly...' : engineError, engineStarting ? 'pending' : 'error');
        return;
    }
    setCompileState($('live').checked ? 'Waiting for edits...' : 'Unsaved changes · Run to preview', 'pending');
    if ($('live').checked && !busy)
        compileTimer = setTimeout(() => compileDocument(), 320);
}

function setDocument(text, name, preferred = '') {
    clearTimeout(compileTimer);
    manuallySelected = '';
    currentNamespace = '';
    documentName = name;
    $('document-name').textContent = name;
    $('document-name').title = name;
    sourceEditor.value = text;
    sourceDirty = false;
    $('fragment-scope').value = preferred.includes('.') ? preferred.split('.')[0] : 'preview';
    compileDocument(preferred);
}

function load() {
    const result = call('load', 'string', ['string'], [JSON.stringify({ ui: definitionRoots, assets: roots })]);
    if (!result)
        fail();
    const parsed = JSON.parse(result);
    definitions = parsed.definitions;
    packDiagnostics = parsed.diagnostics;
    $('packs').textContent = definitionRoots.length ? definitionRoots.map(root => packNames.get(root) || root).join(' · ') : 'No UI templates imported';
    $('control-count').textContent = definitions.length ? `${definitions.length} templates` : 'No templates imported';
    filter();
    filterUiFiles();
    $('namespaces').replaceChildren(...[...new Set(definitions.map(name => name.split('.')[0]))].map(name => {
        const option = document.createElement('option');
        option.value = name;
        return option;
    }));
    status(definitions.length ? `${definitions.length} templates loaded` : 'Standalone editor');
    if (sourceEditor.value.trim())
        compileDocument();
    updateDiagnostics();
}

function filter() {
    const query = $('search').value.trim().toLowerCase();
    const list = $('controls');
    const previous = list.value;
    const fragment = document.createDocumentFragment();
    for (const name of definitions) {
        if (!name.toLowerCase().includes(query))
            continue;
        const option = document.createElement('option');
        option.value = name;
        option.textContent = name;
        fragment.append(option);
    }
    list.replaceChildren(fragment);
    list.value = previous || selected;
    if (!list.value && list.options.length) list.selectedIndex = 0;
    $('open-template').disabled = $('insert-template').disabled = !list.value;
}

function filterUiFiles() {
    const query = $('file-search').value.trim().toLowerCase();
    const list = $('ui-files');
    const previous = list.value;
    const fragment = document.createDocumentFragment();
    let count = 0;
    for (const root of definitionRoots) {
        for (const path of uiFiles.get(root) || []) {
            if (path.endsWith('/_ui_defs.json') || path.endsWith('/_global_variables.json')) continue;
            const label = `${path} · ${packNames.get(root) || root}`;
            if (!label.toLowerCase().includes(query)) continue;
            const option = document.createElement('option');
            option.value = `${root}/${path}`;
            option.textContent = label;
            fragment.append(option);
            ++count;
        }
    }
    list.replaceChildren(fragment);
    list.value = previous;
    if (!list.value && list.options.length) list.selectedIndex = 0;
    $('open-ui-file').disabled = !list.value;
    $('file-count').textContent = `${count} UI files`;
}

function openUiFile() {
    const path = $('ui-files').value;
    if (path && confirmReplace()) setDocument(readText(path), path.split('/').pop());
}

function openDefinition(name) {
    if (!name)
        return;
    const source = call('definition', 'string', ['string'], [name]);
    if (!source)
        fail();
    setDocument(source, `${name} · effective definition`, name);
    $('controls').value = name;
}

function apply() {
    if (engineStopped) return compileDocument();
    if (!selected || $('compile-state').dataset.state === 'error' || $('compile-state').dataset.state === 'pending')
        return compileDocument();
    let payload;
    try { payload = hostPayload($('bindings').value, $('host-profile').value); }
    catch (error) {
        compileError = error.message;
        setCompileState(compileError, 'error');
        updateDiagnostics();
        return false;
    }
    if (!call('bindings', 'number', ['string'], [payload])) {
        compileError = call('error', 'string') || 'Invalid host data';
        setCompileState(compileError, 'error');
        updateDiagnostics();
        return false;
    }
    compileError = '';
    setCompileState('Host data applied', 'ok');
    dirty = true;
    updateDiagnostics();
    return true;
}

async function image(path) {
    if (bitmapCache.has(path))
        return bitmapCache.get(path);
    if (pending.has(path))
        return pending.get(path);
    const promise = (async () => {
        const bytes = fs.readFile(path);
        if (/\.tga$/i.test(path))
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
        dirty = true;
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
    if (!manifest || !ref || !validRelative(ref) || ref.startsWith('#') || ref.startsWith('$') || remoteFailures.has(ref) || pending.has(`remote:${ref}`))
        return;
    const key = `remote:${ref}`;
    const candidates = /\.(png|tga)$/i.test(ref) ? [ref] : [`${ref}.png`, `${ref}.tga`];
    const path = candidates.map(p => casePath(assetPaths, assetCase, p)).find(Boolean);
    if (!path) {
        remoteFailures.add(ref);
        return;
    }
    if (downloads.has(path))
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
        remoteFailures.add(ref);
        console.warn(e);
        dirty = true;
    }
    finally {
        pending.delete(key);
    }
}
function findAsset(name) {
    for (const root of roots) {
        const path = `${root}/${name}`;
        if (fs.analyzePath(path).exists)
            return path;
    }
    return null;
}

function fontAsset(names) {
    for (const root of roots) {
        for (const name of names) {
            const path = `${root}/${name}`;
            if (fs.analyzePath(path).exists)
                return path;
        }
    }
    return null;
}

async function requestFontPage(page) {
    if (page > 255) return;
    if (fontPages.has(page)) return fontPages.get(page);
    const generation = fontGeneration;
    const task = (async () => {
        const suffix = page.toString(16).padStart(2, '0');
        const paths = ['texts/en_US/font', 'font', 'fonts', 'textures/font'].flatMap(folder =>
            [`${folder}/glyph_${suffix.toUpperCase()}.png`, `${folder}/glyph_${suffix}.png`]);
        let path = fontAsset(paths);
        if (!path && manifest) {
            const remote = paths.map(name => casePath(assetPaths, assetCase, name)).find(Boolean);
            if (remote && await vanillaFile(remote))
                path = fontAsset(paths);
        }
        const bitmap = path ? await image(path) : null;
        if (generation !== fontGeneration)
            return;
        minecraftFonts.page(page, bitmap);
        if (path)
            invalidate();
    })().catch(error => console.warn('Font page', page, error));
    fontPages.set(page, task);
    return task;
}

function loadFonts() {
    fontRefreshQueue = fontRefreshQueue.catch(() => {}).then(refreshFonts);
    return fontRefreshQueue;
}

async function refreshFonts() {
    const files = [
        [0, 'Mojangles', /^(mojangles|minecraft|default)[-_ ]?(regular)?\.(ttf|otf|woff2)$/i],
        [1, 'MinecraftTen', /^minecraft[-_ ]?ten[^/]*\.(ttf|otf|woff2)$/i],
        [2, 'MinecraftSeven', /^minecraft[-_ ]?seven[^/]*\.(ttf|otf|woff2)$/i],
        [3, 'MinecraftFive', /^minecraft[-_ ]?five[^/]*\.(ttf|otf|woff2)$/i]
    ];
    for (const [kind, family, pattern] of files) {
        let path;
        for (const root of roots) {
            for (const folder of ['texts/en_US/font', 'font', 'fonts', 'textures/font']) {
                const dir = `${root}/${folder}`;
                if (!fs.analyzePath(dir).exists)
                    continue;
                const name = fs.readdir(dir).filter(name => pattern.test(name)).sort()[0];
                if (name) {
                    path = `${dir}/${name}`;
                    break;
                }
            }
            if (path)
                break;
        }
        if (!path || fontFaces.get(kind)?.path === path)
            continue;
        try {
            const font = new FontFace(family, fs.readFile(path));
            await font.load();
            if (fontFaces.has(kind))
                document.fonts.delete(fontFaces.get(kind).font);
            document.fonts.add(font);
            fontFaces.set(kind, { path, font });
            minecraftFonts.faces.set(kind, family);
        } catch (error) {
            console.warn(error);
        }
    }
    const path = fontAsset(['texts/en_US/font/default8.png', 'font/default8.png', 'fonts/default8.png', 'textures/font/default8.png']);
    minecraftFonts.bedrock(path ? await image(path) : null);
    ++fontGeneration;
    fontPages.clear();
    minecraftFonts.pages.clear();
    if (!minecraftFonts.base.size) await requestFontPage(0);
    invalidate();
}

async function downloadFonts() {
    if (fontFallbackTask)
        return fontFallbackTask;
    fontFallbackTask = (async () => {
        const manifest = await (await cachedFetch('https://piston-meta.mojang.com/mc/game/version_manifest_v2.json')).json();
        const latest = manifest.versions.find(version => version.id === manifest.latest.release);
        const version = await (await cachedFetch(latest.url)).json();
        const client = version.downloads.client;
        if (client.size > 150 * 1024 * 1024)
            throw Error('Client download exceeds limit');
        const data = new Uint8Array(await (await cachedFetch(client.url)).arrayBuffer());
        const digest = Array.from(new Uint8Array(await crypto.subtle.digest('SHA-1', data)), byte =>
            byte.toString(16).padStart(2, '0')).join('');
        if (digest !== client.sha1)
            throw Error('Client download checksum mismatch');
        const zip = zipReader(data);
        const providerPath = 'assets/minecraft/font/include/default.json';
        if (!zip.names.includes(providerPath))
            throw Error('Minecraft bitmap font definitions unavailable');
        const providers = JSON.parse(new TextDecoder().decode(await zip.read(providerPath))).providers;
        for (const provider of providers) {
            if (provider.type !== 'bitmap' || !Array.isArray(provider.chars) ||
                !/^minecraft:font\/[^/]+\.png$/.test(provider.file))
                continue;
            const name = `assets/minecraft/textures/${provider.file.slice('minecraft:'.length)}`;
            if (!zip.names.includes(name))
                continue;
            const bitmap = await createImageBitmap(new Blob([await zip.read(name)], { type: 'image/png' }));
            minecraftFonts.provider(bitmap, provider);
        }
        if (!minecraftFonts.ready)
            throw Error('No usable Minecraft font glyphs were found');
        invalidate();
        assetStatus(`${minecraftFonts.description} · textures loaded as needed`);
    })().catch(error => {
        fontFallbackTask = undefined;
        throw error;
    });
    return fontFallbackTask;
}

const measureUiText = (text, scale, font) => minecraftFonts.layout(ctx, text, scale, font, '#ffffff').width;
const uiLineHeight = (scale, font) => (font === 1 ? 11 : 10) * scale;

function rgb(color) {
    const c = Array.isArray(color) ? color : [1, 1, 1, 1];
    return c.slice(0, 3).map(x => Math.round(Math.max(0, Math.min(1, x)) * 255));
}

function text(node) {
    const p = node.properties;
    const [x, y, w, h] = node.bounds;
    const font = fontKind(p.font_type);
    const factor = Number(p.font_scale_factor ?? 1);
    const scale = (Number.isFinite(factor) ? Math.max(0, Math.min(factor, 64)) : 1) * ({ small: .5, large: 2, extra_large: 4 }[p.font_size] || 1);
    if (scale <= 0) return;
    const lh = uiLineHeight(scale, font);
    const padding = (Number.isFinite(Number(p.line_padding)) ? Number(p.line_padding) : 0) * scale;
    const color = '#' + rgb(p.color).map(c => c.toString(16).padStart(2, '0')).join('');
    const lines = node.lines?.length ? node.lines : String(node.text || '').split('\n');
    const state = { color, bold: false, italic: false, obfuscated: false };
    const options = { ignoreColors: !!p.ignore_color_codes, showSymbol: !!p.show_formatting_symbol };
    let top = y;
    const blockHeight = 8 * scale + padding + (lh + padding) * Math.max(0, lines.length - 1);
    if (p.text_vertical_alignment === 'center')
        top += (h - blockHeight) / 2;
    else if (p.text_vertical_alignment === 'bottom')
        top += h - blockHeight;
    for (const line of lines) {
        const layout = minecraftFonts.layout(ctx, line, scale, font, color, state, options);
        let left = x;
        if (p.text_alignment === 'center')
            left += (w - layout.width) / 2;
        else if (p.text_alignment === 'right')
            left += w - layout.width;
        minecraftFonts.draw(ctx, layout, left, top, scale, font, p.shadow);
        top += lh + padding;
    }
}
const tintSurface = document.createElement('canvas');
const tintCtx = tintSurface.getContext('2d');

function fitCanvas() {
    // A resize triggers a new raster pass at the physical display size, never a second resample.
    dirty = true;
}

function sizeCanvas(raster) {
    for (const target of [surface, canvas]) {
        target.style.width = `${raster.cssWidth}px`;
        target.style.height = `${raster.cssHeight}px`;
    }
}

function setRenderer(name, detail) {
    stage.dataset.renderer = name;
    $('renderer').textContent = detail;
    $('renderer').title = detail;
}

function present(width, height) {
    if (!conduitAvailable) {
        setRenderer('software', lowMemoryDevice ? 'Canvas · mobile rendering' : 'Canvas fallback · jsonui layout');
        return;
    }
    try {
        pendingPixels = ctx.getImageData(0, 0, width, height).data;
        if (canvas.width !== width || canvas.height !== height) {
            canvas.width = width;
            canvas.height = height;
        }
        if (!call('present', 'number', ['number', 'number'], [width, height])) {
            if (++rendererFailures >= 3)
                conduitAvailable = false;
            else
                dirty = true;
            setRenderer('software', 'Canvas fallback · Conduit unavailable');
            return;
        }
        rendererFailures = 0;
        setRenderer('conduit', 'Conduit / WebGL 2 · browser rasterization');
    } catch (error) {
        conduitAvailable = false;
        setRenderer('software', 'Canvas fallback · Conduit unavailable');
        runtimeError = error.message;
        console.warn('Conduit presentation failed:', error);
    } finally {
        pendingPixels = null;
    }
}

function placeholder(node, label) {
    if (!$('guides').checked)
        return false;
    const [x, y, w, h] = node.bounds;
    if (w <= 0 || h <= 0)
        return false;
    ctx.save();
    ctx.fillStyle = '#53627c44';
    ctx.fillRect(x, y, w, h);
    ctx.strokeStyle = '#9ab9f5';
    ctx.lineWidth = .5;
    ctx.setLineDash([2, 2]);
    ctx.strokeRect(x + .25, y + .25, Math.max(0, w - .5), Math.max(0, h - .5));
    if (w >= 22 && h >= 9) {
        ctx.beginPath();
        ctx.rect(x, y, w, h);
        ctx.clip();
        ctx.fillStyle = '#b9c9e4';
        ctx.font = '6px monospace';
        ctx.textBaseline = 'top';
        ctx.fillText(label, x + 2, y + 2, Math.max(1, w - 4));
    }
    ctx.restore();
    return true;
}

function paint(scene, width, height, guiScale) {
    if (stage.clientWidth < 2 || stage.clientHeight < 2) return;
    virtualWidth = width;
    virtualHeight = height;
    const raster = previewRaster(width, height, stage.clientWidth, stage.clientHeight, window.devicePixelRatio || 1, guiScale, $('pixel-perfect').checked, lowMemoryDevice ? 2048 : 4096);
    if (surface.width !== raster.width || surface.height !== raster.height) {
        surface.width = raster.width;
        surface.height = raster.height;
    }
    sizeCanvas(raster);
    stage.dataset.pixelPerfect = $('pixel-perfect').checked ? 'true' : 'false';
    ctx.setTransform(raster.scale, 0, 0, raster.scale, 0, 0);
    ctx.globalAlpha = 1;
    ctx.fillStyle = '#23262d';
    ctx.fillRect(0, 0, width / guiScale, height / guiScale);
    ctx.imageSmoothingEnabled = false;
    let drawn = 0;
    let placeholders = 0;
    let loading = 0;
    for (const node of scene.draws) {
        if (node.kind === 'image' && !node.file)
            void missingTexture(node.texture);
        const [cx, cy, cw, ch] = node.clip;
        const [, , w, h] = node.bounds;
        if (cw <= 0 || ch <= 0 || w <= 0 || h <= 0 || node.alpha <= 0)
            continue;
        const p = node.properties;
        ctx.save();
        try {
            ctx.beginPath();
            ctx.rect(cx, cy, cw, ch);
            ctx.clip();
            ctx.globalAlpha = Math.max(0, Math.min(1, node.alpha * (Array.isArray(p.color) ? p.color[3] ?? 1 : 1)));
            if (node.kind === 'label') {
                text(node);
                if (node.text || node.lines?.some(Boolean))
                    ++drawn;
                else if (placeholder(node, 'Empty text'))
                    ++placeholders;
            } else if (node.kind === 'image') {
                if (!node.file) {
                    if (placeholder(node, node.texture || 'Unbound texture'))
                        ++placeholders;
                    continue;
                }
                if (!bitmapCache.has(node.file)) {
                    void image(node.file);
                    ++loading;
                    continue;
                }
                const img = bitmapCache.get(node.file);
                if (!img) {
                    if (placeholder(node, 'Image unavailable'))
                        ++placeholders;
                    continue;
                }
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
                for (const q of node.quads || []) {
                    ctx.drawImage(source, ...q.src, ...q.dst);
                    ++drawn;
                }
            } else if (placeholder(node, p.renderer || p.renderer_name || node.kind)) {
                ++placeholders;
            }
        } finally {
            ctx.restore();
        }
    }
    present(raster.width, raster.height);
    const count = `${scene.control_count ?? 0} controls · ${drawn} draws`;
    $('draw-count').textContent = placeholders ? `${count} · ${placeholders} guides` : count;
    $('font-state').textContent = minecraftFonts.description;
    $('font-state').title = minecraftFonts.description;
    const empty = $('empty');
    empty.hidden = drawn > 0 || placeholders > 0;
    if (!empty.hidden) {
        empty.textContent = loading ? 'Loading textures...' : scene.control_count ?
            'This control has no visible drawing commands. Try a screen, enable guides, or supply its host bindings.' :
            'No visible controls. Check the selected entry, inherited definitions and host data.';
    }
}

function tick(now) {
    requestAnimationFrame(tick);
    const dt = lastTime ? Math.min(.25, (now - lastTime) / 1000) : 0;
    lastTime = now;
    if (engineStopped || !selected || busy || stage.clientWidth < 2 || stage.clientHeight < 2 || document.hidden)
        return;
    const dpr = window.devicePixelRatio || 1;
    if (dpr !== lastDpr) { lastDpr = dpr; dirty = true; }
    if (!dirty && (!playing || !frame?.animating))
        return;
    dirty = false;
    try {
        const width = Math.floor(Math.max(64, Math.min(4096, Number($('width').value) || 960)));
        const height = Math.floor(Math.max(64, Math.min(4096, Number($('height').value) || 540)));
        const scale = Number($('scale').value) || 1;
        const raw = call('frame', 'string', ['number', 'number', 'number'], [width / scale, height / scale, playing ? dt : 0]);
        if (!raw)
            fail();
        frame = JSON.parse(raw);
        paint(frame, width, height, scale);
        updateDiagnostics();
    } catch (error) {
        runtimeError = error.message;
        updateDiagnostics();
        console.error(error);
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
    const rect = surface.getBoundingClientRect();
    const scale = Number($('scale').value) || 1;
    return [(event.clientX - rect.left) * virtualWidth / Math.max(1, rect.width) / scale,
        (event.clientY - rect.top) * virtualHeight / Math.max(1, rect.height) / scale];
}
const editor = $('text-input');
const touchPointers = new Map();
let composing = false;
function syncTextFocus() {
    if (call('text_focus', 'number')) {
        if (document.activeElement !== editor)
            editor.focus({ preventScroll: true });
    }
    else if (document.activeElement === editor) {
        stage.focus({ preventScroll: true });
    }
}
for (const [name, phase] of [['pointerdown', 0], ['pointerup', 1], ['pointercancel', 2],
    ['pointermove', 3], ['pointerleave', 4]]) {
    stage.addEventListener(name, event => {
        if (engineStopped || busy || !selected)
            return;
        if (phase === 0) {
            if (event.pointerType === 'touch') {
                const [x, y] = point(event);
                touchPointers.set(event.pointerId, { x, y, start: y, scrolling: false });
            }
            stage.focus({ preventScroll: true });
            try { stage.setPointerCapture(event.pointerId); } catch { /* capture may be unavailable */ }
        }
        const touch = touchPointers.get(event.pointerId);
        if (touch && phase === 3) {
            const [, y] = point(event);
            if (touch.scrolling || Math.abs(y - touch.start) > 5) {
                const raw = call('scroll', 'string', ['number', 'number', 'number'], [touch.x, touch.start, touch.y - y]);
                if (raw && JSON.parse(raw).length) {
                    if (!touch.scrolling) inputResult(call('pointer', 'string', ['number', 'number', 'number', 'number'], [2, event.pointerId, ...point(event)]));
                    touch.scrolling = true;
                    inputResult(raw);
                }
                touch.y = y;
                if (touch.scrolling) return;
            }
        }
        if (touch && (phase === 1 || phase === 2)) {
            touchPointers.delete(event.pointerId);
            if (touch.scrolling) return;
        }
        inputResult(call('pointer', 'string', ['number', 'number', 'number', 'number'], [phase, event.pointerId, ...point(event)]));
        if (phase === 0 || phase === 1)
            syncTextFocus();
    });
}
stage.addEventListener('lostpointercapture', event => {
    touchPointers.delete(event.pointerId);
    if (engineStopped || !selected || busy) return;
    inputResult(call('pointer', 'string', ['number', 'number', 'number', 'number'], [2, event.pointerId, ...point(event)]));
});
function key(event) {
    if (engineStopped || busy || !selected || event.isComposing || composing)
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
stage.addEventListener('keydown', event => {
    if (event.target !== editor)
        key(event);
});
editor.addEventListener('keydown', key);
function commitText() {
    if (engineStopped || !editor.value || !selected || busy)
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
    if (!event.isComposing && !composing) commitText();
});
// Mobile keyboards often emit beforeinput rather than physical keydown.
editor.addEventListener('beforeinput', event => {
    if (event.inputType === 'deleteContentBackward' && !editor.value && !engineStopped && selected && !busy) {
        event.preventDefault();
        inputResult(call('key', 'string', ['number'], [7]));
    }
});
stage.addEventListener('wheel', event => {
    if (engineStopped || busy || !selected)
        return;
    event.preventDefault();
    inputResult(call('scroll', 'string', ['number', 'number', 'number'], [...point(event), event.deltaY / 10]));
}, { passive: false });
async function run(task) {
    if (busy)
        return;
    busy = true;
    clearTimeout(compileTimer);
    try {
        await task();
    } catch (error) {
        status('Operation failed');
        packDiagnostics.push(error.message);
        updateDiagnostics();
        console.error(error);
    } finally {
        busy = false;
        dirty = true;
        if ($('live').checked && $('compile-state').dataset.state === 'pending')
            scheduleCompile();
    }
}

function readText(path) {
    return new TextDecoder().decode(fs.readFile(path));
}

function openExample() {
    setDocument(readText('/demo/ui/demo.json'), 'demo.json', 'demo.widgets');
}

function confirmReplace() {
    return !sourceDirty || confirm('Replace the edited document? Download it first to keep your changes.');
}

const starter = {
    namespace: 'preview',
    main: {
        type: 'screen',
        controls: [{
            title: {
                type: 'label',
                text: 'Hello, JSON UI!',
                size: [200, 20],
                anchor_from: 'center',
                anchor_to: 'center',
                text_alignment: 'center',
                shadow: true
            }
        }]
    }
};

$('asset-retry').onclick = () => {
    fontTask = undefined;
    remoteFailures.clear();
    invalidate();
    void prepareAssets();
    void downloadVanilla().catch(error => { packDiagnostics.push(error.message); updateDiagnostics(); });
};
$('font-files').onchange = event => run(async () => {
    for (const file of event.target.files) {
        if (!validRelative(file.name) || file.name.includes('/') || !/\.(ttf|otf|woff2|png)$/i.test(file.name))
            continue;
        if (file.size > 32 * 1024 * 1024)
            throw Error(`Font ${file.name} exceeds 32 MiB`);
        const destination = `/custom/font/${file.name}`;
        write(destination, new Uint8Array(await file.arrayBuffer()));
        bitmapCache.delete(destination);
        for (const [kind, cached] of fontFaces) {
            if (cached.path === destination) {
                document.fonts.delete(cached.font);
                fontFaces.delete(kind);
                minecraftFonts.faces.delete(kind);
            }
        }
    }
    await loadFonts();
    assetStatus(minecraftFonts.description);
    event.target.value = '';
});
$('texture-files').onchange = event => run(async () => {
    await addTextures(event.target.files);
    event.target.value = '';
});
$('texture-search').oninput = filterTextures;
$('textures').onchange = () => $('insert-texture').disabled = !$('textures').value;
$('insert-texture').onclick = () => {
    if ($('textures').value)
        sourceEditor.insert(JSON.stringify($('textures').value));
};
for (const button of document.querySelectorAll('[data-explorer]')) {
    button.onclick = () => {
        for (const tab of document.querySelectorAll('[data-explorer]')) {
            const active = button === tab;
            tab.setAttribute('aria-selected', String(active));
            $(`${tab.dataset.explorer}-panel`).hidden = !active;
        }
    };
}

$('vanilla').onclick = () => run(downloadVanilla);
$('fonts').onclick = () => run(downloadFonts);
$('folder').onchange = event => run(async () => {
    await openFolder(event.target.files);
    event.target.value = '';
});
$('archive').onchange = event => run(async () => {
    await openArchive(event.target.files[0]);
    event.target.value = '';
});
$('demo').onclick = () => {
    if (!busy && confirmReplace())
        openExample();
};
$('new').onclick = () => {
    if (!busy && confirmReplace()) {
        setDocument(JSON.stringify(starter, null, 4), 'untitled.json', 'preview.main');
        sourceEditor.focus();
    }
};
$('open-json').onchange = event => run(async () => {
    const file = event.target.files[0];
    if (file && confirmReplace()) {
        if (file.size > 2 * 1024 * 1024)
            throw Error('Document exceeds 2 MiB');
        setDocument(await file.text(), file.name);
    }
    event.target.value = '';
});
$('save').onclick = () => {
    const url = URL.createObjectURL(new Blob([sourceEditor.value], { type: 'application/json' }));
    const link = document.createElement('a');
    link.href = url;
    link.download = documentName.endsWith('.json') || documentName.endsWith('.jsonc') ? documentName : `${selected || 'ui'}.json`;
    link.click();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
    sourceDirty = false;
};
$('search').oninput = filter;
$('controls').onchange = () => {
    $('open-template').disabled = $('insert-template').disabled = !$('controls').value;
};
$('open-template').onclick = () => {
    if (!busy && confirmReplace()) {
        try { openDefinition($('controls').value); }
        catch (error) {
            compileError = error.message;
            setCompileState(error.message, 'error');
            updateDiagnostics();
        }
    }
};
$('controls').ondblclick = () => $('open-template').click();
$('insert-template').onclick = () => {
    const name = $('controls').value;
    if (name) sourceEditor.insert(JSON.stringify(`control@${name}`) + ': {}');
};
$('file-search').oninput = filterUiFiles;
$('ui-files').onchange = () => $('open-ui-file').disabled = !$('ui-files').value;
$('open-ui-file').onclick = openUiFile;
$('ui-files').ondblclick = openUiFile;
$('pixel-perfect').onchange = () => { dirty = true; };
$('fragment-scope').onchange = () => { if (!busy) compileDocument(''); };
$('host-profile').onchange = () => { if (!busy) apply(); };
$('entry').onchange = event => { manuallySelected = event.target.value; compileDocument(manuallySelected); };
$('compile').onclick = () => { if (!busy && compileDocument() && matchMedia('(max-width: 790px)').matches) showPanel('preview'); };
$('live').onchange = scheduleCompile;
$('source').addEventListener('keydown', event => {
    if ((event.ctrlKey || event.metaKey) && event.key === 'Enter') {
        event.preventDefault();
        if (!busy)
            compileDocument();
    }
});
$('apply').onclick = () => { if (!busy) apply(); };
$('bindings').oninput = () => {
    if ($('live').checked && !busy) {
        clearTimeout(compileTimer);
        compileTimer = setTimeout(() => {
            if ($('compile-state').dataset.state === 'pending' || !selected)
                compileDocument();
            else
                apply();
        }, 320);
    }
};
$('play').onclick = () => {
    playing = !playing;
    $('play').textContent = playing ? 'Pause' : 'Play';
    dirty = true;
};
for (const id of ['width', 'height', 'scale', 'guides'])
    $(id).onchange = () => dirty = true;
for (const button of document.querySelectorAll('[data-tab]')) {
    button.onclick = () => {
        for (const tab of document.querySelectorAll('[data-tab]')) {
            const active = button === tab;
            tab.setAttribute('aria-selected', String(active));
            $(`${tab.dataset.tab}-panel`).hidden = !active;
        }
    };
}
function showPanel(panel) {
    $('workspace').dataset.panel = panel;
    for (const button of document.querySelectorAll('button[data-panel]'))
        button.setAttribute('aria-pressed', String(button.dataset.panel === panel));
    fitCanvas();
}
for (const button of document.querySelectorAll('button[data-panel]'))
    button.onclick = () => showPanel(button.dataset.panel);
const presets = { desktop: [960, 540, 2, 'desktop'], phone: [1280, 720, 3, 'pocket'], portrait: [720, 1280, 2, 'pocket'], tablet: [1024, 768, 2, 'pocket'] };
function setDevice(name, refresh = true) {
    if (!presets[name]) return;
    const [w, h, scale, profile] = presets[name];
    $('width').value = w; $('height').value = h; $('scale').value = scale;
    $('host-profile').value = profile;
    if (refresh && !busy && selected) apply();
    dirty = true;
}
$('device').onchange = () => setDevice($('device').value);
if (touchDevice) { const preset = innerHeight > innerWidth ? 'portrait' : 'phone'; $('device').value = preset; setDevice(preset, false); }
for (const id of ['width', 'height', 'scale']) $(id).addEventListener('input', () => { $('device').value = 'custom'; });
// The visual viewport shrinks around mobile keyboards; keep the editor and footer in view.
function resizeViewport() {
    if (window.visualViewport && touchDevice) document.documentElement.style.setProperty('--visual-height', `${Math.round(window.visualViewport.height)}px`);
    fitCanvas();
}
window.visualViewport?.addEventListener('resize', resizeViewport);
resizeViewport();
document.addEventListener('visibilitychange', fitCanvas);
new ResizeObserver(fitCanvas).observe(stage);
window.addEventListener('resize', fitCanvas);
canvas.addEventListener('webglcontextlost', event => {
    event.preventDefault();
    conduitAvailable = false;
    setRenderer('software', 'Canvas fallback · WebGL context lost');
    dirty = true;
});
roots = ['/custom', '/vanilla', '/demo'];
// Source editing is independent of the WASM module and optional assets. Seed the
// document before awaiting anything that might fail (including the module import).
setAssetControls(false);
setDocument(JSON.stringify(starter, null, 4), 'untitled.json', 'preview.main');
async function initialTemplates() {
    const config = await import('./preview-config.js').catch(() => ({ localUiArchive: false }));
    if (config.localUiArchive) {
        try {
            const response = await fetch('./vanilla-ui.zip');
            if (!response.ok) throw Error(`Local UI archive: ${response.status}`);
            await openArchive(new File([await response.blob()], 'vanilla-ui.zip'));
            return;
        } catch (error) {
            if (engineStopped) return;
            packDiagnostics.push(error.message);
            updateDiagnostics();
        }
    }
    await downloadVanilla();
}
async function startEngine() {
    try {
        const { default: createModule } = await import('./jsonui-preview.js');
        module = await createModule({ canvas, printErr: console.warn, copyUiPixels, measureUiText });
        // Attach callbacks after initialization as well, for modularized builds.
        module.copyUiPixels = copyUiPixels;
        module.measureUiText = measureUiText;
        bridge = createWasmBridge(module, stopEngine);
        fs = module.FS;
        if (!fs || typeof fs.mkdirTree !== 'function' || typeof fs.writeFile !== 'function')
            throw Error('WebAssembly filesystem export missing; rebuild the preview.');
        fs.mkdirTree('/custom');
        fs.mkdirTree('/vanilla');
        engineStopped = false;
        engineStarting = false;
        load();
        if (engineStopped) return;
        setAssetControls(true);
    } catch (error) {
        if (engineStarting || !engineStopped) stopEngine(error);
        return;
    }
    // Optional packs/fonts must not stop an otherwise working editor.
    void prepareAssets();
    void initialTemplates().catch(error => {
        if (engineStopped) return;
        packDiagnostics.push(`Vanilla UI unavailable: ${error.message}. Import a UI ZIP to work offline.`);
        updateDiagnostics();
        status('Standalone editor · import UI ZIP or retry vanilla');
    });
}
void startEngine();
requestAnimationFrame(tick);

if (nativeEditor) {
    $('editor-engine').textContent = 'Touch editor';
} else void createMonacoEditor({
    element: $('source-editor'),
    value: () => sourceEditor.value,
    cursor: $('cursor-position'),
    onChange: () => {
        sourceDirty = true;
        scheduleCompile();
    },
    onRun: () => {
        if (!busy)
            compileDocument();
    },
    textures: () => textureNames,
    definitions: () => definitions,
    scope: () => $('fragment-scope').value,
    bindings: () => $('bindings').value
}).then(next => {
    sourceEditor = next;
    $('editor-engine').textContent = 'Monaco';
}).catch(error => {
    $('editor-engine').textContent = 'Basic editor';
    console.warn('Monaco unavailable; using the built-in editor', error);
});
