import { spawn } from 'node:child_process';
import { randomUUID } from 'node:crypto';
import { existsSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import { createServer } from 'node:http';
import { dirname, resolve } from 'node:path';
import { createInterface } from 'node:readline';
import { parseArgs } from 'node:util';
import { scenarios, fixtures } from './scenarios.mjs';

// 本机双人演练。只有宿主持有完整开局配置，网页各自绑定一个席位。
const { positionals, values } = parseArgs({
	allowPositionals: true,
	options: {
		scenario: { type: 'string', default: 'default' },
		'client-host': { type: 'string' }, launcher: { type: 'boolean' }, 'no-browser': { type: 'boolean' },
	},
});
const scenario = scenarios.get(values.scenario);
if (!scenario) {
	console.error('可选对局 ' + [...scenarios.keys()].join(' | '));
	process.exit(1);
}
const root = resolve(import.meta.dirname, '../../..');
const assets = resolve(positionals[1] ?? resolve(root, 'tests/assets'));
const cardTexts = JSON.parse(await readFile(resolve(assets, 'cards.zh-CN.json'), 'utf8'));
const executable = resolve(positionals[0] ?? resolve(root, 'out/build/x64-Debug/src/server/cg-server.exe'));
const hostExecutable = values['client-host'] ?? resolve(dirname(executable), '../client-host/cg-client-host.exe');
const { cards, decks, extra_decks, guide } = scenario;
const room = { session: 1, tickets: [randomUUID(), randomUUID()], seed: 42, decks, extra_decks };

// 只接受卡密与固定的客户端资源名，不向浏览器提供目录访问或房间配置。
const files = new Map([
	['/', ['index.html', 'text/html']], ['/arena.css', ['arena.css', 'text/css']],
	['/client.mjs', ['client.mjs', 'text/javascript']], ['/arena.mjs', ['arena.mjs', 'text/javascript']],
]);
const web = createServer(async (request, response) => {
	const file = files.get(request.url);
	const card = /^\/cards\/(\d{1,10})\.(jpg|json)$/.exec(request.url);
	try {
		if (request.url === '/guide.json') {
			response.writeHead(200, { 'Content-Type': 'application/json' }).end(JSON.stringify(guide ?? null));
		} else if (file) {
			const data = await readFile(resolve(import.meta.dirname, file[0]));
			response.writeHead(200, { 'Content-Type': file[1] + '; charset=utf-8' }).end(data);
		} else if (card?.[2] === 'jpg') {
			const data = await readFile(resolve(assets, 'pics', card[1] + '.jpg'));
			response.writeHead(200, { 'Content-Type': 'image/jpeg' }).end(data);
		} else if (card) {
			response.writeHead(200, { 'Content-Type': 'application/json' }).end(JSON.stringify(fixtures.get(Number(card[1])) ?? cardTexts[card[1]] ?? {}));
		} else {
			response.writeHead(404).end();
		}
	} catch {
		response.writeHead(404).end();
	}
});

function openSeats(links) {
	const chrome = [process.env.ProgramFiles, process.env['ProgramFiles(x86)'], process.env.LOCALAPPDATA]
		.filter(Boolean)
		.map(directory => resolve(directory, 'Google/Chrome/Application/chrome.exe'))
		.find(existsSync) ?? 'chrome.exe';
	const browser = spawn(chrome, ['--new-window', ...links], { detached: true, stdio: 'ignore' });
	browser.on('error', error => console.error('Chrome 启动失败,请手动打开上方两个链接', error.message));
	browser.unref();
}

const hosts = [];
let stopping = false;
const server = launch(executable, '对局服务');

function stop() {
	if (stopping) return;
	stopping = true;
	for (const host of hosts) host.stdin.end('stop\n');
	server.stdin.end('stop\n');
	web.close();
	web.closeAllConnections();
}

function launch(path, label) {
	const child = spawn(path, [], { cwd: root, windowsHide: true, stdio: ['pipe', 'pipe', 'inherit'] });
	function failed(error) {
		if (stopping) return;
		console.error(label + '启动或运行失败', error.message);
		process.exitCode = 1;
		input.close();
	}
	child.on('error', failed);
	child.stdin.on('error', failed);
	child.on('close', code => {
		if (!stopping) failed(new Error('进程提前退出'));
		if (code !== 0) process.exitCode = 1;
	});
	return child;
}

async function startSeat(port, origin, ticket, seat) {
	const host = launch(hostExecutable, '操作客户端');
	hosts.push(host);
	const token = randomUUID();
	const player = seat ? 'second' : 'first';
	const lines = createInterface({ input: host.stdout });
	host.stdin.write(JSON.stringify({ port, session: room.session, player, ticket, origin, token }) + '\n');
	for await (const line of lines) {
		const params = new URLSearchParams({ port: JSON.parse(line).port, token });
		return origin + '/#' + params;
	}
	throw new Error('操作客户端未返回端口');
}

server.stdin.write(JSON.stringify({ cards: [cards].flat().map(path => resolve(root, path)), rooms: [room] }) + '\n');
const lines = createInterface({ input: server.stdout });
lines.on('line', line => {
	const { port } = JSON.parse(line);
	if (!port) {
		console.log('权威重放', line);
		return;
	}
	if (stopping) return;
	web.listen(0, '127.0.0.1', async () => {
		if (stopping) return;
		const origin = 'http://127.0.0.1:' + web.address().port;
		try {
			const links = await Promise.all(room.tickets.map((ticket, seat) => startSeat(port, origin, ticket, seat)));
			if (stopping) return;
			console.log('先手', links[0]);
			console.log('后手', links[1]);
			if (guide) console.log(guide.title, ...guide.steps);
			console.log('输入 stop 结束并核对重放。');
			if (values.launcher && !values['no-browser']) openSeats(links);
		} catch (error) {
			if (!stopping) {
				console.error(error.message);
				process.exitCode = 1;
				input.close();
			}
		}
	});
});
const input = createInterface({ input: process.stdin });
input.on('line', line => {
	if (line.trim() === 'stop') input.close();
});
input.on('close', stop);
process.on('SIGINT', () => input.close());

// Visual Studio 强制停止启动器时,子进程仍可能持有控制台
if (values.launcher) {
	const launcher = process.ppid;
	setInterval(() => {
		try {
			process.kill(launcher, 0);
		} catch (error) {
			if (error.code === 'ESRCH') input.close();
		}
	}, 1000).unref();
}
