// Runtime asset selection, independent of the renderer's emergency fonts.
export const javaFontVersion = '1.21.5';
export const javaFontCache = `jsonui-java-font-${javaFontVersion}-v2`;
export const notoFontUrl = 'https://raw.githubusercontent.com/google/fonts/99c71a05dd6b9e1224bd42d3ecef52ad91f72f65/ofl/notosans/NotoSans%5Bwdth%2Cwght%5D.ttf';

export function fontResourcePath(path) {
    // Native font_system uses font/ and upper-case hex page names.
    const match = /^(texts\/[^/]+\/)?fonts?\/(.+)$/i.exec(path);
    if (!match || !/\.(?:png|tga|ttf|otf|json|fontdata|dat)$/i.test(match[2])) return null;
    const relative = match[2].replace(/^(default8|ascii_sga|notfound|font_metadata|emoticons)(\.[^.]+)$/i, (_, name, ext) => name.toLowerCase() + ext.toLowerCase()).replace(/(^|\/)(glyph_|smooth_)([0-9a-f]{2})(\.[^.]+)$/i,
        (_, prefix, kind, page, ext) => `${prefix}${kind.toLowerCase()}${page.toUpperCase()}${ext.toLowerCase()}`);
    return `${match[1] || ''}font/${relative}`;
}

export function primaryBitmap(path) {
    return /^(?:texts\/en_US\/)?font\/default8\.(?:png|tga)$/i.test(fontResourcePath(path) || path);
}

export function runtimeFontPlan(paths) {
    const primary = [], additional = [], language = [];
    for (const path of paths) {
        if (primaryBitmap(path)) primary.push(path);
        else if (fontResourcePath(path) && (!path.startsWith('texts/') || /^texts\/(?:en_US|en_GB)\//i.test(path))) additional.push(path);
        else if (/^texts\/(?:en_US|en_GB)\.lang$/i.test(path)) language.push(path);
    }
    return { primary, additional, language };
}

// Do not decide from a human-readable font description (e.g. GNU Unifont).
// A real primary bitmap is needed, including on low-memory/touch devices.
export function needsMinecraftBitmap(hasPrimaryBitmap) {
    return !hasPrimaryBitmap;
}

function providerPath(id) {
    const match = /^(?:minecraft:)?([a-zA-Z0-9_./-]+)$/.exec(id || '');
    if (!match || match[1].split('/').some(part => !part || part === '..' || part === '.')) return null;
    return `assets/minecraft/font/${match[1]}.json`;
}

export async function bitmapProviders(zip) {
    const names = new Set(zip.names), visited = new Set(), result = [];
    async function visit(path) {
        if (!path || visited.has(path) || visited.size >= 64 || !names.has(path)) return;
        visited.add(path);
        const doc = JSON.parse(new TextDecoder().decode(await zip.read(path)));
        for (const provider of doc.providers || []) {
            if (provider.type === 'reference') await visit(providerPath(provider.id));
            else if (provider.type === 'bitmap' && Array.isArray(provider.chars) && (provider.height ?? 8) === 8 &&
                /^minecraft:font\/[a-zA-Z0-9_.-]+\.png$/.test(provider.file || '')) result.push(provider);
        }
    }
    await visit('assets/minecraft/font/default.json');
    await visit('assets/minecraft/font/include/default.json');
    return result;
}

export function isSaveShortcut(event) {
    return !!(event.ctrlKey || event.metaKey) && !event.altKey && !event.shiftKey &&
        String(event.key).toLowerCase() === 's';
}
