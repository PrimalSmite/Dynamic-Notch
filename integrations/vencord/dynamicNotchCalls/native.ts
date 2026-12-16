import { execFile } from "child_process";
import type { IpcMainInvokeEvent } from "electron";
import * as fs from "fs";
import * as net from "net";
import * as path from "path";

export interface NotchCallAction {
    action: string;
    callId: string;
    app?: string;
}

const SOCKET_PATH = path.join(process.env.XDG_RUNTIME_DIR || "/tmp", "dynamic-notch-calls.sock");
const NATIVE_IPC_SOCKET_PATH = path.join(process.env.XDG_RUNTIME_DIR || "/tmp", "dynamic-notch-native.sock");

let server: net.Server | null = null;
const actionQueue: NotchCallAction[] = [];
let waiter: ((item: NotchCallAction | null) => void) | null = null;

function pushAction(item: NotchCallAction) {
    if (waiter) {
        const resolve = waiter;
        waiter = null;
        resolve(item);
        return;
    }
    if (actionQueue.length > 32) actionQueue.shift();
    actionQueue.push(item);
}

function removeStaleSocket() {
    try {
        if (fs.existsSync(SOCKET_PATH)) {
            fs.unlinkSync(SOCKET_PATH);
        }
    } catch {
        // Ignore stale socket cleanup failures
    }
}

function cleanupServer() {
    if (server) {
        try {
            server.close();
        } catch {
            // Ignore close errors
        }
        server = null;
    }
    removeStaleSocket();
    if (waiter) {
        const resolve = waiter;
        waiter = null;
        resolve(null);
    }
    actionQueue.length = 0;
}

process.on("exit", cleanupServer);

export async function startBridge(_: IpcMainInvokeEvent): Promise<{ ok: boolean; socketPath: string; error?: string }> {
    if (server) {
        return { ok: true, socketPath: SOCKET_PATH };
    }

    removeStaleSocket();

    return new Promise(resolve => {
        const srv = net.createServer(conn => {
            let buf = "";
            conn.setEncoding("utf8");
            conn.on("data", chunk => {
                buf += chunk;
                let idx: number;
                while ((idx = buf.indexOf("\n")) !== -1) {
                    const line = buf.slice(0, idx).trim();
                    buf = buf.slice(idx + 1);
                    if (!line) continue;
                    try {
                        const parsed = JSON.parse(line);
                        if (parsed && typeof parsed.action === "string") {
                            pushAction({
                                action: parsed.action,
                                callId: String(parsed.callId ?? ""),
                                app: typeof parsed.app === "string" ? parsed.app : undefined
                            });
                        }
                    } catch {
                        // Ignore malformed JSON payloads
                    }
                }
            });
            conn.on("end", () => {
                const tail = buf.trim();
                if (!tail) return;
                try {
                    const parsed = JSON.parse(tail);
                    if (parsed && typeof parsed.action === "string") {
                        pushAction({
                            action: parsed.action,
                            callId: String(parsed.callId ?? ""),
                            app: typeof parsed.app === "string" ? parsed.app : undefined
                        });
                    }
                } catch {
                    // Ignore malformed tail
                }
            });
            conn.on("error", () => {});
        });

        srv.once("error", err => {
            server = null;
            resolve({ ok: false, socketPath: SOCKET_PATH, error: String(err) });
        });

        srv.listen(SOCKET_PATH, () => {
            server = srv;
            try {
                fs.chmodSync(SOCKET_PATH, 0o600);
            } catch {
                // Ignore chmod errors
            }
            resolve({ ok: true, socketPath: SOCKET_PATH });
        });
    });
}

export async function stopBridge(_: IpcMainInvokeEvent): Promise<void> {
    cleanupServer();
}

export async function waitNextAction(_: IpcMainInvokeEvent): Promise<NotchCallAction | null> {
    if (actionQueue.length > 0) {
        return actionQueue.shift() ?? null;
    }
    if (!server) return null;

    return new Promise(resolve => {
        // Replace any previous waiter cleanly
        if (waiter) {
            const prev = waiter;
            waiter = null;
            prev(null);
        }
        waiter = resolve;
    });
}

function findRunningQsPid(): Promise<string | null> {
    return new Promise(resolve => {
        execFile("pgrep", ["-n", "-x", "qs"], { timeout: 1500 }, (err, stdout) => {
            if (err) {
                resolve(null);
                return;
            }
            const pid = stdout.trim();
            resolve(/^\d+$/.test(pid) ? pid : null);
        });
    });
}

function sendNativeIpc(method: string, args: string[]): Promise<boolean> {
    return new Promise(resolve => {
        if (!fs.existsSync(NATIVE_IPC_SOCKET_PATH)) {
            resolve(false);
            return;
        }
        const useUnitSep =
            method === "callIncoming" ||
            method === "callActive" ||
            method === "callUpdate" ||
            method === "callEnd";
        const payload =
            (args.length > 0
                ? `${method}${useUnitSep ? "\x1f" : " "}${args.join(useUnitSep ? "\x1f" : " ")}`
                : method) + "\n";

        let settled = false;
        const done = (ok: boolean) => {
            if (settled) return;
            settled = true;
            resolve(ok);
        };

        const sock = net.createConnection(NATIVE_IPC_SOCKET_PATH, () => {
            sock.end(payload);
        });
        sock.setTimeout(1000, () => {
            sock.destroy();
            done(false);
        });
        sock.on("close", () => done(true));
        sock.on("error", () => done(false));
    });
}

export async function sendIpc(
    _: IpcMainInvokeEvent,
    qsPath: string,
    method: string,
    args: string[]
): Promise<{ ok: boolean; error?: string }> {
    const cleanPath = (qsPath || "").trim();
    const safeArgs = (args || []).map(a => String(a ?? ""));

    if (await sendNativeIpc(method, safeArgs)) {
        return { ok: true };
    }

    let cmdArgs: string[];
    if (cleanPath.length > 0) {
        cmdArgs = ["-p", cleanPath, "ipc", "call", "island", method, ...safeArgs];
    } else {
        const pid = await findRunningQsPid();
        if (pid) {
            cmdArgs = ["ipc", "--pid", pid, "call", "island", method, ...safeArgs];
        } else {
            cmdArgs = ["ipc", "-n", "call", "island", method, ...safeArgs];
        }
    }

    return new Promise(resolve => {
        execFile("qs", cmdArgs, { timeout: 3000 }, err => {
            if (err) {
                resolve({ ok: false, error: err.message });
            } else {
                resolve({ ok: true });
            }
        });
    });
}
