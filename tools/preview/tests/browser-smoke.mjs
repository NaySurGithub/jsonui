// Run against the actual assembled site before GitHub Pages deployment.
import { chromium } from 'playwright';
import assert from 'node:assert/strict';
import { createServer } from 'node:http';
import { readFile } from 'node:fs/promises';
import { extname, resolve, sep } from 'node:path';
import { zipReader } from '../web/zip.js';

const root = resolve(process.argv[2] || 'build-web/site');
const mime = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.wasm': 'application/wasm', '.json': 'application/json', '.zip': 'application/zip', '.ttf': 'font/ttf' };
const server = createServer(async (request, response) => {
    try {
        const pathname = decodeURIComponent(new URL(request.url, 'http://localhost').pathname);
        const file = resolve(root, '.' + (pathname === '/' ? '/index.html' : pathname));
        if (!file.startsWith(root + sep)) throw Error('invalid path');
        const data = await readFile(file);
        response.writeHead(200, { 'Content-Type': mime[extname(file)] || 'application/octet-stream', 'Cache-Control': 'no-store' });
        response.end(data);
    } catch {
        response.writeHead(404); response.end();
    }
});
await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
const origin = `http://127.0.0.1:${server.address().port}`;
let browser;
try {
    browser = await chromium.launch({ args: ['--no-sandbox'], ...(process.env.CHROME_PATH ? { executablePath: process.env.CHROME_PATH } : {}) });
    const errors = [];
    async function open(options = {}) {
        const context = await browser.newContext(options);
        // Verify boot and real supplied UI definitions even without a network connection.
        await context.route('**/*', route => route.request().url().startsWith(origin + '/') ? route.continue() : route.abort());
        const page = await context.newPage();
        page.on('pageerror', error => errors.push(error.message));
        page.setDefaultTimeout(90000);
        return { context, page };
    }
    const waitCompiled = (page, name) => page.waitForFunction(name =>
        document.getElementById('compile-state').dataset.state === 'ok' &&
        document.getElementById('entry').value === name, name);
    const waitDraw = page => page.waitForFunction(() => /[1-9]\d* draws/.test(document.getElementById('draw-count').textContent));
    const waitTemplates = page => page.waitForFunction(() => parseInt(document.getElementById('control-count').textContent) > 1000);
    const desktop = await open({ viewport: { width: 1440, height: 900 } });
    await desktop.page.goto(origin);
    await waitCompiled(desktop.page, 'preview.main');
    await waitDraw(desktop.page);
    await waitTemplates(desktop.page);
    await desktop.page.waitForFunction(() => document.getElementById('editor-engine').textContent === 'Monaco');
    assert.ok(await desktop.page.locator('.monaco-editor').count());
    // Exercise the large real document rather than a small synthetic JSON string.
    const zip = zipReader(new Uint8Array(await readFile(resolve(root, 'vanilla-ui.zip'))));
    const hudPath = zip.names.find(path => /(^|\/)hud_screen\.json$/i.test(path));
    assert.ok(hudPath, 'HUD fixture not found');
    const hud = await zip.read(hudPath);
    assert.ok(hud.length > 65536);
    await desktop.page.locator('#open-json').setInputFiles({ name: 'hud_screen.json', mimeType: 'application/json', buffer: Buffer.from(hud) });
    await waitCompiled(desktop.page, 'hud.hud_screen');
    await desktop.page.waitForFunction(() => parseInt(document.getElementById('draw-count').textContent) > 2);
    await desktop.context.close();
    console.log('Desktop: real WASM boot, Monaco, bundled templates, and large HUD compilation passed');

    const mobile = await open({ viewport: { width: 390, height: 844 }, deviceScaleFactor: 3, isMobile: true, hasTouch: true });
    await mobile.page.goto(origin);
    await waitCompiled(mobile.page, 'preview.main');
    await mobile.page.locator('button[data-panel="preview"]').click();
    await waitDraw(mobile.page);
    assert.equal(await mobile.page.locator('#editor-engine').textContent(), 'Touch editor');
    assert.equal(await mobile.page.locator('#stage').getAttribute('data-renderer'), 'software');
    await mobile.context.close();
    console.log('Mobile: starter document and touch canvas rendering passed');

    const broken = await open({ viewport: { width: 390, height: 844 }, isMobile: true, hasTouch: true });
    // Recreate the previous ABI mismatch; source editing must survive it.
    await broken.page.route('**/jsonui-preview.js', route => route.fulfill({ contentType: 'text/javascript', body: 'export default async () => ({ _malloc() {}, _free() {}, ccall() {} });' }));
    await broken.page.goto(origin);
    await broken.page.waitForFunction(() => document.getElementById('compile-state').textContent.includes('missing stringToUTF8'));
    assert.match(await broken.page.locator('#source').inputValue(), /Hello, JSON UI!/);
    const source = '{"namespace":"recovery","main":{"type":"screen"}}';
    await broken.page.locator('#source').fill(source);
    assert.equal(await broken.page.locator('#source').inputValue(), source);
    const downloadPromise = broken.page.waitForEvent('download');
    await broken.page.locator('#save').click();
    const download = await downloadPromise;
    assert.equal(await readFile(await download.path(), 'utf8'), source);
    await broken.context.close();
    console.log('Recovery: incompatible WASM reports actionable error; source editing and download still work');
    assert.deepEqual(errors, [], `Uncaught browser errors: ${errors.join('; ')}`);
} finally {
    await browser?.close();
    await new Promise(resolve => server.close(resolve));
}
