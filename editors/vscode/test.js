'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vscode = require('vscode');

async function waitFor(condition, description) {
    const deadline = Date.now() + 15000;
    while (Date.now() < deadline) {
        const result = condition();
        if (result) return result;
        await new Promise(resolve => setTimeout(resolve, 50));
    }
    throw new Error(`Timed out waiting for ${description}`);
}

async function run() {
    const folder = path.resolve(__dirname, '..', 'lsp-demo');
    const app = vscode.Uri.file(path.join(folder, 'app.y1'));
    const extension = vscode.extensions.getExtension('yy42-local.yy42-lsp-demo');
    assert.ok(extension, 'The local demo extension is loaded');
    await extension.activate();
    const dependency = await vscode.workspace.openTextDocument(path.join(folder, 'data.y1'));
    const disk = fs.readFileSync(dependency.uri.fsPath, 'utf8');
    const target = await vscode.workspace.openTextDocument(app);
    assert.ok(vscode.window.visibleTextEditors.some(editor => editor.document === target));
    assert.ok(vscode.window.visibleTextEditors.some(editor => editor.document === dependency));
    await vscode.window.showTextDocument(target);
    assert.equal(target.languageId, 'y1');
    const finding = await waitFor(
        () => vscode.languages.getDiagnostics(app).find(item => item.code === 'E0122'),
        'E0122 on the call in app.y1',
    );
    const call = target.lineAt(7).text;
    assert.equal(finding.range.start.line, 7);
    assert.ok(finding.range.start.character >= call.indexOf('data.items'));

    const edit = new vscode.WorkspaceEdit();
    edit.delete(dependency.uri, new vscode.Range(0, 0, 0, 'const '.length));
    try {
        assert.equal(await vscode.workspace.applyEdit(edit), true);
        await waitFor(() => vscode.languages.getDiagnostics(app).length === 0,
            'diagnostic removal after an unsaved dependency edit');
        assert.equal(fs.readFileSync(dependency.uri.fsPath, 'utf8'), disk);
        console.log('VS Code displays E0122 and clears it after an unsaved dependency edit.');
        if (process.env.YY42_LSP_DEMO_TEST_RESULT) {
            fs.writeFileSync(process.env.YY42_LSP_DEMO_TEST_RESULT, 'VS Code LSP demo passed\n');
        }
    } finally {
        if (dependency.isDirty) {
            await vscode.window.showTextDocument(dependency);
            await vscode.commands.executeCommand('workbench.action.files.revert');
        }
    }
}

module.exports = { run };
