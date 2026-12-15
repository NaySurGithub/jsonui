import test from 'node:test';
import assert from 'node:assert/strict';
import { createWasmBridge } from '../web/wasm-bridge.js';
import { emergencyGlyphs } from '../web/fallback-glyphs.js';

// Reproduce the production modularized ABI: no public HEAPU8, only the
// explicitly exported runtime writer. Actual WebAssembly.Memory grows here.
test('large UTF-8 document and host data use heap, survive memory growth, and free temporary buffers', () => {
    const memory = new WebAssembly.Memory({ initial: 1 });
    let next = 16;
    const released = [];
    const source = 'HUD 🌍 日本語 '.repeat(24000);
    const module = { _malloc(size) {
        const ptr = next; next += size;
        if (next > memory.buffer.byteLength)
            memory.grow(Math.ceil((next - memory.buffer.byteLength) / 65536));
        return ptr;
    }, _free(ptr) { released.push(ptr); }, stringToUTF8(text, ptr, capacity) {
        const view = new Uint8Array(memory.buffer);
        const bytes = new TextEncoder().encode(text);
        assert.equal(capacity, bytes.length + 1);
        view.set(bytes, ptr);
        view[ptr + bytes.length] = 0;
    }, ccall(name, type, types, args) {
        assert.equal(name, 'jsonui_preview_compile');
        assert.deepEqual(types, ['number', 'number', 'number', 'number']);
        const view = new Uint8Array(memory.buffer);
        const read = ptr => new TextDecoder().decode(view.subarray(ptr, view.indexOf(0, ptr)));
        assert.equal(read(args[0]), source);
        assert.equal(read(args[1]), '');
        assert.equal(read(args[2]), '{}');
        assert.equal(read(args[3]), 'hud');
        return 'ok';
    }};
    assert.equal(module.HEAPU8, undefined);
    assert.equal(createWasmBridge(module)('compile', 'string', ['string', 'string', 'string', 'string'], [source, '', '{}', 'hud']), 'ok');
    assert.equal(released.length, 4);
});
test('missing runtime exports fail with actionable deployment diagnostics', () => {
    assert.throws(() => createWasmBridge({ _malloc() {}, _free() {}, ccall() {} }), /missing stringToUTF8.*matching preview JS and WASM/);
});
test('temporary heap memory is freed if allocation or writing fails', () => {
    const released = [];
    let count = 0;
    const call = createWasmBridge({ _malloc() { return ++count === 1 ? 32 : 0; }, _free(ptr) { released.push(ptr); }, stringToUTF8() {}, ccall() { assert.fail('must not enter native function'); } });
    assert.throws(() => call('compile', 'string', ['string', 'string'], ['hello', 'world']), /Not enough WebAssembly memory/);
    assert.deepEqual(released, [32]);
});
test('a trapped WASM module cannot be accidentally re-entered', () => {
    let calls = 0, fatal = 0;
    const call = createWasmBridge({ _malloc() {}, _free() {}, stringToUTF8() {}, ccall() { calls++; throw new WebAssembly.RuntimeError('memory access out of bounds'); } }, () => fatal++);
    assert.throws(() => call('frame', 'string'), /WebAssembly stopped/);
    assert.throws(() => call('frame', 'string'), /WebAssembly stopped/);
    assert.equal(calls, 1); assert.equal(fatal, 1);
});
test('emergency glyphs have bounded ink and printable ASCII coverage', () => {
    const glyphs = emergencyGlyphs(); assert.equal(glyphs.length, 94);
    for (const g of glyphs) { assert.ok(g.width > 0 && g.width <= 5); assert.ok(g.rows.length <= 8); assert.ok(g.rows.every(r => r >= 0 && r <= 31)); }
});
