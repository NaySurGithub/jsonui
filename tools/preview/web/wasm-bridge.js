// ccall's string arguments are copied onto Emscripten's fixed-size C stack.
// JSON UI documents and host data can be megabytes; use owned heap buffers instead.
export function createWasmBridge(module, onFatal = () => {}) {
    // Do not depend on Module.HEAPU8: modularized Emscripten builds need not
    // expose their heap views. The exported writer always uses the current heap.
    for (const name of ['_malloc', '_free', 'stringToUTF8', 'ccall']) {
        if (typeof module?.[name] !== 'function')
            throw Error(`WebAssembly bridge missing ${name}; rebuild and deploy the matching preview JS and WASM files.`);
    }
    const encoder = new TextEncoder();
    let failure;
    return function call(name, returnType, types = [], values = []) {
        if (failure) throw failure;
        const buffers = [];
        try {
            const args = values.map((value, index) => {
                if (types[index] !== 'string') return value;
                if (value == null) return 0;
                const text = String(value);
                const size = encoder.encode(text).length + 1;
                const ptr = module._malloc(size);
                if (!ptr) throw Error('Not enough WebAssembly memory for the document');
                buffers.push(ptr);
                module.stringToUTF8(text, ptr, size);
                return ptr;
            });
            return module.ccall(`jsonui_preview_${name}`, returnType,
                types.map(type => type === 'string' ? 'number' : type), args);
        } catch (error) {
            if (error instanceof WebAssembly.RuntimeError) {
                failure = Error(`WebAssembly stopped: ${error.message}. Download your edits and reload the editor.`, { cause: error });
                onFatal(failure);
                throw failure;
            }
            throw error;
        } finally {
            // A trap may have corrupted the stack or allocator. Never re-enter a trapped instance.
            if (!failure) for (const ptr of buffers) module._free(ptr);
        }
    };
}
