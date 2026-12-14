import { schema, snippets, completionContext, matching } from './language.js';

let library;

async function loadMonaco() {
    if (!library) {
        library = (async () => {
            const css = document.createElement('link');
            css.rel = 'stylesheet';
            css.href = new URL('./monaco/editor.css', import.meta.url).href;
            const ready = new Promise((resolve, reject) => {
                css.onload = resolve;
                css.onerror = () => reject(Error('Monaco stylesheet unavailable'));
            });
            document.head.append(css);
            const [{ monaco }] = await Promise.all([import('./monaco/editor.js'), ready]);
            return monaco;
        })().catch(error => {
            library = undefined;
            throw error;
        });
    }
    return library;
}

function references(source) {
    return [...source.matchAll(/[#$][a-zA-Z_][a-zA-Z0-9_.-]*/g)].map(match => match[0]);
}

function documentDefinitions(source) {
    const namespace = /"namespace"\s*:\s*"([^"\\]+)"/.exec(source)?.[1];
    if (!namespace)
        return [];
    return [...source.matchAll(/"([^"\\]+)"\s*:\s*\{\s*(?:"type"|"\$[^"\\]+")/g)]
        .map(match => `${namespace}.${match[1].split('@')[0]}`);
}

export async function createMonacoEditor(options) {
    const { element, value, cursor, onChange, onRun, textures, definitions, bindings } = options;
    const monaco = await loadMonaco();
    const uri = monaco.Uri.parse('inmemory://jsonui/preview.jsonc');
    monaco.languages.json.jsonDefaults.setDiagnosticsOptions({
        validate: true,
        allowComments: true,
        trailingCommas: 'ignore',
        enableSchemaRequest: false,
        schemas: [{ uri: 'https://theperlinproject.github.io/jsonui/schema.json', fileMatch: [uri.toString()], schema }]
    });
    const model = monaco.editor.createModel(value(), 'json', uri);
    const provider = monaco.languages.registerCompletionItemProvider('json', {
        triggerCharacters: ['"', ':', '/', '@', '#', '$', '.'],
        provideCompletionItems(current, position) {
            if (current !== model)
                return { suggestions: [] };
            const context = completionContext(current.getLineContent(position.lineNumber), position.column);
            const line = current.getLineContent(position.lineNumber);
            const suffix = context.kind === 'snippet' ? '' : /^(?:\\.|[^"\\])*/.exec(line.slice(position.column - 1))?.[0] || '';
            const range = new monaco.Range(position.lineNumber, context.start, position.lineNumber, position.column + suffix.length);
            let values;
            switch (context.kind) {
                case 'texture': values = textures(); break;
                case 'template': values = [...documentDefinitions(current.getValue()), ...definitions()]; break;
                case 'binding': values = [...references(current.getValue()), ...references(bindings())]; break;
                case 'snippet':
                    return { suggestions: snippets.map(([label, detail, insertText]) => ({
                        label, detail, insertText, range,
                        kind: monaco.languages.CompletionItemKind.Snippet,
                        insertTextRules: monaco.languages.CompletionItemInsertTextRule.InsertAsSnippet
                    })) };
                default: return { suggestions: [] };
            }
            return { suggestions: matching(values, context.prefix).map(label => ({
                label, insertText: label, range,
                detail: `JSON UI ${context.kind}`,
                kind: context.kind === 'texture' ? monaco.languages.CompletionItemKind.File :
                    monaco.languages.CompletionItemKind.Reference
            })) };
        }
    });
    const mount = document.createElement('div');
    mount.className = 'monaco-mount';
    element.append(mount);
    let editor;
    try {
        editor = monaco.editor.create(mount, {
            model,
            theme: 'vs-dark',
            automaticLayout: true,
            tabSize: 4,
            insertSpaces: true,
            fontSize: 13,
            lineHeight: 21,
            minimap: { enabled: false },
            scrollBeyondLastLine: false,
            wordWrap: 'off',
            renderWhitespace: 'selection',
            quickSuggestions: { other: true, comments: false, strings: true },
            suggestOnTriggerCharacters: true,
            folding: true,
            bracketPairColorization: { enabled: true },
            guides: { indentation: true, bracketPairs: true },
            accessibilitySupport: 'auto',
            ariaLabel: 'JSON UI source'
        });
    } catch (error) {
        mount.remove();
        model.dispose();
        provider.dispose();
        throw error;
    }
    for (const child of [...element.children]) {
        if (child !== mount)
            child.remove();
    }
    let replacing = false;
    editor.onDidChangeModelContent(() => {
        if (!replacing)
            onChange(model.getValue());
    });
    editor.onDidChangeCursorPosition(event => {
        const { lineNumber, column } = event.position;
        cursor.textContent = `Ln ${lineNumber}, Col ${column}`;
    });
    editor.addCommand(monaco.KeyMod.CtrlCmd | monaco.KeyCode.Enter, onRun);
    return {
        get value() { return model.getValue(); },
        set value(text) {
            replacing = true;
            model.setValue(text);
            editor.setPosition({ lineNumber: 1, column: 1 });
            editor.setScrollTop(0);
            replacing = false;
        },
        insert(text) {
            editor.executeEdits('jsonui', [{ range: editor.getSelection(), text, forceMoveMarkers: true }]);
            editor.focus();
        },
        focus() { editor.focus(); },
        dispose() {
            provider.dispose();
            editor.dispose();
            model.dispose();
        }
    };
}
