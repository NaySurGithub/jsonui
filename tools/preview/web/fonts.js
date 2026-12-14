const cp437 = 'ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜø£Ø×ƒáíóúñÑªº¿®¬½¼¡«»░▒▓│┤╡╢╖╕╣║╗╝╜╛┐└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀αβΓπΣσμτΦΘΩδ∞∅∈∩≡±≥≤⌠⌡÷≈°∙·√ⁿ²■\0';

const colors = {
    0: '#000000', 1: '#0000aa', 2: '#00aa00', 3: '#00aaaa',
    4: '#aa0000', 5: '#aa00aa', 6: '#ffaa00', 7: '#aaaaaa',
    8: '#555555', 9: '#5555ff', a: '#55ff55', b: '#55ffff',
    c: '#ff5555', d: '#ff55ff', e: '#ffff55', f: '#ffffff',
    g: '#ddd605', h: '#e3d4d1', i: '#cecaca', j: '#443a3b',
    m: '#971607', n: '#b4684d', p: '#deb12d', q: '#47a036',
    s: '#2cbaa8', t: '#21497b', u: '#9a5cc6', v: '#eb7114'
};

export function fontKind(value) {
    const key = String(value || '').toLowerCase().replace(/[_ -]/g, '');
    return ({ minecraftten: 1, minecraftseven: 2, minecraftfive: 3, minecraftfiveregular: 3 })[key] || 0;
}

export function bedrockRows() {
    const chars = Array.from({ length: 128 }, (_, i) => String.fromCodePoint(i));
    chars.push(...cp437);
    return Array.from({ length: 16 }, (_, row) => chars.slice(row * 16, row * 16 + 16).join(''));
}

export function inkBounds(data, width, x, y, w, h) {
    let first = w;
    let last = -1;
    for (let row = 0; row < h; ++row) {
        for (let col = 0; col < w; ++col) {
            if (data[((y + row) * width + x + col) * 4 + 3]) {
                first = Math.min(first, col);
                last = Math.max(last, col);
            }
        }
    }
    return last < first ? null : { first, last };
}

export function atlasGlyphs(image, data, rows, height = 8, ascent = 7, mode = 'bitmap') {
    const cells = rows.map(row => Array.from(row));
    const columns = cells[0]?.length || 0;
    if (!columns || cells.some(row => row.length !== columns) ||
        image.width % columns || image.height % cells.length)
        return new Map();
    const w = image.width / columns;
    const h = image.height / cells.length;
    const unit = height / h;
    const result = new Map();
    for (let row = 0; row < cells.length; ++row) {
        for (let col = 0; col < columns; ++col) {
            const char = cells[row][col];
            if (char === '\0' || char === ' ' || char === '\t')
                continue;
            const x = col * w;
            const y = row * h;
            const bounds = inkBounds(data, image.width, x, y, w, h);
            if (!bounds)
                continue;
            const trim = mode === 'page' ? bounds.first : 0;
            const width = bounds.last - trim + 1;
            const colored = mode === 'page' && char.codePointAt(0) >= 0xe000 && char.codePointAt(0) <= 0xf8ff;
            const factor = colored ? 1 : unit;
            const glyph = {
                image, x: x + trim, y, w: width, h,
                width: width * factor, height: h * factor,
                advance: Math.round(width * factor) + 1,
                top: colored ? (8 - h) / 2 : 7 - ascent,
                colored
            };
            result.set(char, glyph);
        }
    }
    return result;
}

export function styledCharacters(text, color, state = { color, bold: false, italic: false, obfuscated: false }) {
    const characters = Array.from(text);
    const result = [];
    for (let i = 0; i < characters.length; ++i) {
        const char = characters[i];
        if (char === '\u00a7' && i + 1 < characters.length) {
            const code = characters[i + 1].toLowerCase();
            if (Object.hasOwn(colors, code)) {
                state.color = colors[code];
            } else if (code === 'r') {
                Object.assign(state, { color, bold: false, italic: false, obfuscated: false });
            } else if (code === 'l') {
                state.bold = true;
            } else if (code === 'o') {
                state.italic = true;
            } else if (code === 'k') {
                state.obfuscated = true;
            } else {
                result.push({ char, ...state });
                continue;
            }
            ++i;
            continue;
        }
        result.push({ char, ...state });
    }
    return result;
}

export function darken(color) {
    return /^#[0-9a-f]{6}$/i.test(color) ? '#' + [1, 3, 5].map(i =>
        Math.floor(parseInt(color.slice(i, i + 2), 16) / 4).toString(16).padStart(2, '0')).join('') : '#222222';
}

export class MinecraftFonts {
    constructor(requestPage) {
        this.requestPage = requestPage;
        this.base = new Map();
        this.fallback = new Map();
        this.pages = new Map();
        this.faces = new Map();
        this.tintCache = new WeakMap();
        this.scratch = document.createElement('canvas');
        this.scratchContext = this.scratch.getContext('2d', { willReadFrequently: true });
    }

    pixels(image) {
        this.scratch.width = image.width;
        this.scratch.height = image.height;
        this.scratchContext.drawImage(image, 0, 0);
        return this.scratchContext.getImageData(0, 0, image.width, image.height).data;
    }

    bedrock(image) {
        this.base = image ? atlasGlyphs(image, this.pixels(image), bedrockRows(),
            image.height / image.width * 8, 7) : new Map();
    }

    provider(image, provider) {
        const glyphs = atlasGlyphs(image, this.pixels(image), provider.chars,
            provider.height || 8, provider.ascent || 7);
        for (const [char, glyph] of glyphs) {
            if (!this.fallback.has(char))
                this.fallback.set(char, glyph);
        }
    }

    page(number, image) {
        if (!image) {
            this.pages.set(number, new Map());
            return;
        }
        const rows = Array.from({ length: 16 }, (_, row) => Array.from({ length: 16 }, (_, col) =>
            String.fromCodePoint(number * 256 + row * 16 + col)).join(''));
        this.pages.set(number, atlasGlyphs(image, this.pixels(image), rows, 8, 7, 'page'));
    }

    glyph(char) {
        if (char === ' ' || char === '\t' || char === '\u00a0')
            return { advance: 4 };
        if (char === '\u200c' || char === '\u200d')
            return { advance: 0 };
        const code = char.codePointAt(0);
        const page = code >> 8;
        if (code >= 128 && !this.pages.has(page))
            this.requestPage(page);
        return this.pages.get(page)?.get(char) || this.base.get(char) || this.fallback.get(char);
    }

    get ready() {
        return this.base.size > 0 || this.fallback.size > 0 || this.faces.has(0);
    }

    family(kind) {
        return this.faces.get(kind) || this.faces.get(0) || this.faces.get(2) || '';
    }

    fontString(kind, scale, style) {
        const family = this.family(kind);
        const decorations = `${style.italic ? 'italic ' : ''}${style.bold ? 'bold ' : ''}`;
        return `${decorations}${(kind === 1 ? 10 : 8) * scale}px ${family ? `"${family}", ` : ''}monospace`;
    }

    layout(context, text, scale, kind, color, state) {
        const items = styledCharacters(text, color, state);
        let width = 0;
        for (const item of items) {
            const useTheme = kind !== 0 && this.faces.has(kind);
            item.glyph = useTheme ? null : this.glyph(item.char);
            if (item.glyph) {
                item.advance = (item.glyph.advance + (item.bold && item.glyph.image ? 1 : 0)) * scale;
            } else if (!useTheme && this.ready && !this.family(kind)) {
                item.glyph = this.glyph('?');
                item.advance = (item.glyph?.advance || 6) * scale;
            } else {
                context.font = this.fontString(kind, scale, item);
                item.advance = context.measureText(item.char).width;
            }
            width += item.advance;
        }
        return { items, width };
    }

    tinted(glyph, color) {
        if (glyph.colored || color === '#ffffff')
            return { image: glyph.image, x: glyph.x, y: glyph.y };
        let cache = this.tintCache.get(glyph.image);
        if (!cache) {
            cache = new Map();
            this.tintCache.set(glyph.image, cache);
        }
        const key = `${glyph.x}:${glyph.y}:${glyph.w}:${glyph.h}:${color}`;
        if (!cache.has(key)) {
            if (cache.size >= 2048)
                cache.delete(cache.keys().next().value);
            const canvas = document.createElement('canvas');
            canvas.width = glyph.w;
            canvas.height = glyph.h;
            const context = canvas.getContext('2d');
            context.drawImage(glyph.image, glyph.x, glyph.y, glyph.w, glyph.h, 0, 0, glyph.w, glyph.h);
            context.globalCompositeOperation = 'source-in';
            context.fillStyle = color;
            context.fillRect(0, 0, glyph.w, glyph.h);
            cache.set(key, canvas);
        }
        return { image: cache.get(key), x: 0, y: 0 };
    }

    draw(context, layout, x, y, scale, kind, shadow) {
        context.imageSmoothingEnabled = false;
        context.textBaseline = 'top';
        for (const item of layout.items) {
            let glyph = item.glyph;
            if (item.obfuscated && glyph?.image) {
                const substitute = this.glyph(String.fromCharCode(33 + Math.floor(Math.random() * 94)));
                if (substitute?.advance === glyph.advance)
                    glyph = substitute;
            }
            const paint = (color, dx, dy) => {
                if (glyph?.image) {
                    const source = this.tinted(glyph, color);
                    context.save();
                    context.translate(x + dx, y + dy + glyph.top * scale);
                    if (item.italic)
                        context.transform(1, 0, -.25, 1, glyph.height * scale * .25, 0);
                    const width = glyph.width * scale;
                    const height = glyph.height * scale;
                    context.drawImage(source.image, source.x, source.y, glyph.w, glyph.h, 0, 0, width, height);
                    if (item.bold)
                        context.drawImage(source.image, source.x, source.y, glyph.w, glyph.h, scale, 0, width, height);
                    context.restore();
                } else if (!glyph) {
                    context.font = this.fontString(kind, scale, item);
                    context.fillStyle = color;
                    context.fillText(item.char, x + dx, y + dy);
                }
            };
            if (shadow)
                paint(darken(item.color), scale, scale);
            paint(item.color, 0, 0);
            x += item.advance;
        }
    }
}
