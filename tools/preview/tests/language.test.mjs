import test from 'node:test';
import assert from 'node:assert/strict';
import { schema, snippets, completionContext, matching } from '../web/language.js';

const context = text => completionContext(text, text.length + 1);

test('texture, template and binding completion contexts', () => {
    assert.equal(context('  "texture": "textures/ui/but').kind, 'texture');
    assert.equal(context('  "texture": "textures/ui/but').prefix, 'textures/ui/but');
    assert.equal(context('  "label@common.').kind, 'template');
    assert.equal(context('  "label@common.').prefix, 'common.');
    assert.equal(context('  "text": "#capt').kind, 'binding');
    assert.equal(context('  "size": "$control').kind, 'binding');
    assert.equal(context('  "grid_item_template": "inventory.').kind, 'template');
    assert.equal(context('  "type": "label').kind, 'none');
    assert.equal(context('    ').kind, 'snippet');
});

test('completions are deduplicated and bounded', () => {
    assert.deepEqual(matching(['a', 'B', 'b', 'B', 3], 'b'), ['B', 'b']);
    assert.equal(matching(Array.from({ length: 2000 }, (_, i) => `texture${i}`), '').length, 150);
});

test('schema describes controls, binding properties and extension points', () => {
    const control = schema.definitions.control;
    assert.equal(control.additionalProperties, true);
    assert.ok(control.properties.type.anyOf[0].enum.includes('slider'));
    assert.ok(control.properties.slider_box_control);
    assert.ok(control.properties.anchor_from.anyOf[0].enum.includes('center'));
    assert.ok(schema.definitions.binding.properties.binding_condition.anyOf[0].enum.includes('visibility_changed'));
    assert.ok(snippets.some(snippet => snippet[0] === 'label'));
});
