'use strict';

const { spawn } = require('node:child_process');

class StdioClient {
    constructor(executable, onNotification, onLog) {
        this.requests = new Map();
        this.nextId = 1;
        this.buffer = Buffer.alloc(0);
        this.bodySize = null;
        this.onNotification = onNotification;
        this.onLog = onLog;
        this.child = spawn(executable, ['--stdio'], { windowsHide: true });
        this.child.stdout.on('data', chunk => {
            try {
                this.read(chunk);
            } catch (error) {
                this.fail(error);
                this.child.kill();
            }
        });
        this.child.stderr.on('data', text => onLog(text.toString('utf8')));
        this.child.stdin.on('error', error => this.fail(error));
        this.child.on('error', error => this.fail(error));
        this.child.on('close', (code, signal) => {
            if (!this.stopping) this.fail(new Error(`y1-lsp exited (${code ?? signal})`));
        });
    }

    fail(error) {
        if (this.error) return;
        this.error = error;
        for (const { reject } of this.requests.values()) reject(error);
        this.requests.clear();
        this.onLog(error.message);
    }

    read(chunk) {
        this.buffer = Buffer.concat([this.buffer, chunk]);
        while (true) {
            if (this.bodySize === null) {
                const boundary = this.buffer.indexOf('\r\n\r\n');
                if (boundary < 0) {
                    if (this.buffer.length > 8192) throw new Error('Oversized LSP header');
                    return;
                }
                const header = this.buffer.subarray(0, boundary).toString('ascii');
                const length = /^Content-Length:\s*(\d+)\s*$/im.exec(header);
                if (!length) throw new Error('LSP response has no Content-Length');
                this.bodySize = Number(length[1]);
                if (this.bodySize > 32 * 1024 * 1024) throw new Error('Oversized LSP response');
                this.buffer = this.buffer.subarray(boundary + 4);
            }
            if (this.buffer.length < this.bodySize) return;
            const message = JSON.parse(this.buffer.subarray(0, this.bodySize).toString('utf8'));
            this.buffer = this.buffer.subarray(this.bodySize);
            this.bodySize = null;
            if (message.method && message.id !== undefined) {
                this.send({ id: message.id, error: { code: -32601, message: 'Method not found' } });
            } else if (message.method) {
                this.onNotification(message.method, message.params);
            } else {
                const waiter = this.requests.get(message.id);
                if (!waiter) continue;
                this.requests.delete(message.id);
                if (message.error) waiter.reject(new Error(message.error.message));
                else waiter.resolve(message.result);
            }
        }
    }

    send(message) {
        if (this.error) throw this.error;
        const body = Buffer.from(JSON.stringify({ jsonrpc: '2.0', ...message }), 'utf8');
        const header = Buffer.from(`Content-Length: ${body.length}\r\n\r\n`);
        this.child.stdin.write(Buffer.concat([header, body]));
    }

    request(method, params) {
        const id = this.nextId++;
        return new Promise((resolve, reject) => {
            this.requests.set(id, { resolve, reject });
            try {
                this.send({ id, method, params });
            } catch (error) {
                this.requests.delete(id);
                reject(error);
            }
        });
    }

    notify(method, params) {
        if (!this.error) this.send({ method, params });
    }

    async stop() {
        this.stopping = true;
        if (this.error || this.child.exitCode !== null) return;
        const timer = setTimeout(() => {
            this.fail(new Error('Timed out stopping y1-lsp'));
            this.child.kill();
        }, 1500);
        try {
            await this.request('shutdown');
            this.notify('exit');
            this.child.stdin.end();
        } catch (error) {
            this.onLog(error.message);
            this.child.kill();
        } finally {
            clearTimeout(timer);
        }
    }
}

module.exports = { StdioClient };
