'use strict';

const fs = require('node:fs');
const path = require('node:path');
const vscode = require('vscode');
const { StdioClient } = require('./stdio');

let client;

async function activate(context) {
    const demo = path.resolve(context.extensionPath, '..', 'lsp-demo');
    const openDemo = async () => {
        const app = await vscode.workspace.openTextDocument(path.join(demo, 'app.y1'));
        const data = await vscode.workspace.openTextDocument(path.join(demo, 'data.y1'));
        await vscode.window.showTextDocument(app, { viewColumn: vscode.ViewColumn.One, preview: false });
        await vscode.window.showTextDocument(data, {
            viewColumn: vscode.ViewColumn.Beside, preview: false, preserveFocus: true
        });
        await vscode.commands.executeCommand('workbench.actions.view.problems');
    };
    context.subscriptions.push(vscode.commands.registerCommand('yy42.openLspDemo', openDemo));
    const binary = process.platform === 'win32' ? 'y1-lsp.exe' : 'y1-lsp';
    const executable = path.resolve(context.extensionPath, '..', '..', 'build', 'g0', binary);
    if (!fs.existsSync(executable)) {
        vscode.window.showErrorMessage(`YY42: build the language server with python tools/build.py. Expected ${executable}`);
        return;
    }
    const output = vscode.window.createOutputChannel('YY42 Language Server');
    const diagnostics = vscode.languages.createDiagnosticCollection('y1');
    context.subscriptions.push(output, diagnostics);
    const versions = new Map();
    const supported = document => document.languageId === 'y1' && document.uri.scheme === 'file';

    client = new StdioClient(executable, (method, params) => {
        if (method !== 'textDocument/publishDiagnostics') return;
        const uri = vscode.Uri.parse(params.uri);
        const version = versions.get(uri.toString());
        if (params.version !== undefined && params.version !== version) return;
        diagnostics.set(uri, params.diagnostics.map(item => {
            const { start, end } = item.range;
            const range = new vscode.Range(start.line, start.character, end.line, end.character);
            const severity = [null, vscode.DiagnosticSeverity.Error, vscode.DiagnosticSeverity.Warning,
                vscode.DiagnosticSeverity.Information, vscode.DiagnosticSeverity.Hint];
            const diagnostic = new vscode.Diagnostic(range, item.message,
                severity[item.severity] ?? vscode.DiagnosticSeverity.Error);
            diagnostic.source = item.source || 'y1';
            diagnostic.code = item.code;
            return diagnostic;
        }));
    }, text => output.appendLine(text.trimEnd()));

    try {
        await client.request('initialize', {
            processId: process.pid,
            rootUri: vscode.workspace.workspaceFolders?.[0]?.uri.toString() ?? null,
            capabilities: {
                general: { positionEncodings: ['utf-16'] },
                textDocument: { publishDiagnostics: { versionSupport: true } }
            }
        });
    } catch (error) {
        vscode.window.showErrorMessage(`YY42 language server could not start. ${error.message}`);
        return;
    }
    client.notify('initialized', {});

    const open = document => {
        if (!supported(document)) return;
        const uri = document.uri.toString();
        versions.set(uri, document.version);
        client.notify('textDocument/didOpen', { textDocument: {
            uri, languageId: document.languageId, version: document.version, text: document.getText()
        } });
    };
    context.subscriptions.push(
        vscode.workspace.onDidOpenTextDocument(open),
        vscode.workspace.onDidChangeTextDocument(({ document, contentChanges }) => {
            const uri = document.uri.toString();
            if (!versions.has(uri) || !contentChanges.length) return;
            versions.set(uri, document.version);
            client.notify('textDocument/didChange', {
                textDocument: { uri, version: document.version },
                contentChanges: [{ text: document.getText() }]
            });
        }),
        vscode.workspace.onDidCloseTextDocument(document => {
            const uri = document.uri.toString();
            if (!versions.delete(uri)) return;
            client.notify('textDocument/didClose', { textDocument: { uri } });
        })
    );
    for (const document of vscode.workspace.textDocuments) open(document);

    const demoUri = vscode.Uri.file(demo).toString();
    if (vscode.workspace.workspaceFolders?.some(folder => folder.uri.toString() === demoUri)) {
        await openDemo();
    }
}

async function deactivate() {
    await client?.stop();
}

module.exports = { activate, deactivate };
