// Resolve both normal resource packs and archives containing only the ui directory.
export function validRelative(path) {
    return typeof path === 'string' && !!path && !path.startsWith('/') && !/[\\:\0]/.test(path) &&
        path.split('/').every(part => part && part !== '..' && part !== '.');
}

export function packEntries(entries, folderName = '') {
    const safe = entries.filter(entry => validRelative(entry.name));
    const manifests = safe.filter(entry => /(^|\/)manifest\.json$/i.test(entry.name));
    const registries = safe.filter(entry => /(^|\/)_ui_defs\.json$/i.test(entry.name));
    const shortest = list => list.sort((a, b) => a.name.length - b.name.length)[0];
    const manifest = shortest(manifests);
    const registry = shortest(registries);
    const uiFile = safe.find(entry => /(^|\/)ui\/[^/]+\.json$/i.test(entry.name));
    const root = manifest ? manifest.name.slice(0, -'manifest.json'.length) :
        registry ? registry.name.slice(0, -'_ui_defs.json'.length) :
        uiFile ? uiFile.name.slice(0, uiFile.name.lastIndexOf('ui/')) : '';
    // A registry at ui/_ui_defs.json belongs to the pack root, not the UI root.
    const prefix = !manifest && registry && /(?:^|\/)ui\/$/i.test(root) ? root.slice(0, -3) : root;
    const uiOnly = !manifest && !uiFile && (!!registry || /^ui(?:\.zip)?$/i.test(folderName) ||
        safe.some(entry => /(?:^|\/)_global_variables\.json$/i.test(entry.name)) ||
        safe.some(entry => /(?:^|\/)[^/]+_screen\.json$/i.test(entry.name)) ||
        (safe.length > 0 && safe.every(entry => /\.json$/i.test(entry.name))));
    const result = new Map();
    for (const entry of safe) {
        if (!entry.name.startsWith(prefix))
            continue;
        let path = entry.name.slice(prefix.length);
        if (uiOnly && /\.json$/i.test(path))
            path = 'ui/' + path;
        if (!validRelative(path) || !(/^(ui|textures|font|fonts|texts)\//.test(path) || path === 'manifest.json'))
            continue;
        if (result.has(path))
            throw Error(`Duplicate pack path: ${path}`);
        result.set(path, { ...entry, path });
    }
    return [...result.values()];
}

// Keep the virtual game resolution independent of the browser's physical canvas.
export function previewRaster(width, height, availableWidth, availableHeight, dpr = 1) {
    const ratio = Math.max(.01, Math.min(availableWidth / width, availableHeight / height));
    dpr = Number.isFinite(dpr) && dpr > 0 ? dpr : 1;
    const physicalScale = Math.min(ratio * dpr, 4096 / width, 4096 / height);
    const w = Math.max(1, Math.round(width * physicalScale));
    const h = Math.max(1, Math.round(height * physicalScale));
    return { width: w, height: h, cssWidth: w / dpr, cssHeight: h / dpr };
}

// Exact spelling wins. Case fallback must be unique, matching the native asset resolver.
export function caseIndex(paths) {
    const folded = new Map();
    for (const path of paths) {
        const key = path.toLowerCase();
        if (!folded.has(key)) folded.set(key, path);
        else if (folded.get(key) !== path) folded.set(key, null);
    }
    return folded;
}

export function casePath(paths, folded, path) {
    return paths.has(path) ? path : folded.get(path.toLowerCase()) || null;
}
