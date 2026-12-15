import test from 'node:test';
import assert from 'node:assert/strict';
import { createWasmBridge } from '../web/wasm-bridge.js';
import { emergencyGlyphs } from '../web/fallback-glyphs.js';

test('large UTF-8 document and host data use heap, survive memory growth, and free temporary buffers', () => {
    let next = 16;
    const released = [];
    const source = 'HUD 🌍 日本語 '.repeat(24000);
    const module = { HEAPU8: new Uint8Array(32), _malloc(size) {
        const ptr = next; next += size;
        const grown = new Uint8Array(next); grown.set(this.HEAPU8); this.HEAPU8 = grown;
        return ptr;
    }, _free(ptr) { released.push(ptr); }, ccall(name, type, types, args) {
        assert.equal(name,'jsonui_preview_compile'); assert.deepEqual(types,['number','number']);
        const read = ptr => new TextDecoder().decode(this.HEAPU8.subarray(ptr, this.HEAPU8.indexOf(0, ptr)));
        assert.equal(read(args[0]),source); assert.equal(read(args[1]),'{}'); return 'ok';
    }};
    assert.equal(createWasmBridge(module)('compile','string',['string','string'],[source,'{}']),'ok');
    assert.equal(released.length,2);
});
test('a trapped WASM module cannot be accidentally re-entered', () => {
    let calls=0, fatal=0;
    const call = createWasmBridge({ccall(){calls++; throw new WebAssembly.RuntimeError('memory access out of bounds');}},()=>fatal++);
    assert.throws(()=>call('frame','string'),/WebAssembly stopped/);
    assert.throws(()=>call('frame','string'),/WebAssembly stopped/);
    assert.equal(calls,1); assert.equal(fatal,1);
});
test('emergency glyphs have bounded ink and printable ASCII coverage', () => {
    const glyphs=emergencyGlyphs(); assert.equal(glyphs.length,94);
    for (const g of glyphs) { assert.ok(g.width>0&&g.width<=5); assert.ok(g.rows.length<=8); assert.ok(g.rows.every(r=>r>=0&&r<=31)); }
});
