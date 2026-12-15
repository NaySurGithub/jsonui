// JSONC for UI metadata/completion and host data. Preserve comment-looking text in strings.
export function parseJsonc(source) {
    const stripped = String(source).replace(/^\uFEFF/, '').replace(/"(?:\\[\s\S]|[^"\\])*"|\/\/[^\r\n]*|\/\*[\s\S]*?\*\//g,
        token => token.startsWith('/') ? token.replace(/[^\r\n]/g, ' ') : token);
    return JSON.parse(stripped.replace(/"(?:\\[\s\S]|[^"\\])*"|,\s*(?=[}\]])/g,
        token => token.startsWith(',') ? token.slice(1) : token));
}

// These are preview-only environment variables, not live game/controller bindings.
export const desktopDefaults = Object.freeze({
    $desktop_screen: true, $pocket_screen: false, $touch: false, $mouse: true,
    $controller: false, $is_desktop: true, $win10_edition: true, $microsoft_os: true,
    $ms_platform: true, $ignore_edu_pause: true, $is_edu: false,
    $screen_transitions_enabled: false, $is_mobile_vr: false,
    $left_horizontal_safezone_size: 0, $right_horizontal_safezone_size: 0,
    $top_vertical_safezone_size: 0, $bottom_vertical_safezone_size: 0
});

export const pocketDefaults = Object.freeze({
    ...desktopDefaults, $desktop_screen: false, $pocket_screen: true, $touch: true,
    $mouse: false, $is_desktop: false, $win10_edition: false, $microsoft_os: false,
    $ms_platform: false, $is_android: true, $is_ios: false
});

export function hostPayload(source, profile) {
    const data = parseJsonc(source);
    if (!data || typeof data !== 'object' || Array.isArray(data))
        throw Error('Host data must be a JSON object');
    return JSON.stringify(profile === "pocket" ? { ...pocketDefaults, ...data } :
        profile === "desktop" || profile === true ? { ...desktopDefaults, ...data } : data);
}

export function documentDefinitions(source, scope = 'preview') {
    let data;
    try { data = parseJsonc(source); }
    catch { try { data = parseJsonc(`{\n${source}\n}`); } catch { return []; } }
    if (!data || typeof data !== 'object' || Array.isArray(data))
        return [];
    const namespace = typeof data.namespace === 'string' ? data.namespace : scope;
    return Object.entries(data).filter(([key, value]) => key !== 'namespace' && !key.startsWith('$') &&
        value && typeof value === 'object' && !Array.isArray(value))
        .map(([key]) => `${namespace}.${key.split('@')[0]}`);
}
