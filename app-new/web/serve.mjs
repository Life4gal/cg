import { spawn } from 'node:child_process';
import { randomUUID } from 'node:crypto';
import { existsSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import { createServer } from 'node:http';
import { resolve } from 'node:path';
import { createInterface } from 'node:readline';
import { parseArgs } from 'node:util';

// 本机双人演练。只有宿主持有完整开局配置，网页各自绑定一个席位。
const { positionals, values } = parseArgs({
	allowPositionals: true,
	options: { launcher: { type: 'boolean' }, 'no-browser': { type: 'boolean' } },
});
const root = resolve(import.meta.dirname, '../..');
const assets = resolve(positionals[1] ?? resolve(root, 'tests-new/assets'));
const cardTexts = JSON.parse(await readFile(resolve(assets, 'cards.zh-CN.json'), 'utf8'));
const executable = resolve(positionals[0] ?? resolve(root, 'out/build/x64-Debug/app-new/server/cg-server-new.exe'));
const deck = [8240199, 71039903, 2295440, 97017120, 55144522, 89631139, 83764718, 33508719,
	97017120, 8240199, 71039903, 2295440, 89631139, 97017120, 71039903, 8240199];
const room = {
	session: 1, tickets: [randomUUID(), randomUUID()], seed: 42,
	decks: [deck, deck], extra_decks: [[23995346], [23995346]],
};

// 只接受卡密与固定的客户端资源名，不向浏览器提供目录访问或房间配置。
const files = new Map([
	['/', ['index.html', 'text/html']], ['/arena.css', ['arena.css', 'text/css']],
	['/client.mjs', ['client.mjs', 'text/javascript']], ['/arena.mjs', ['arena.mjs', 'text/javascript']],
]);
const web = createServer(async (request, response) => {
	const file = files.get(request.url);
	const card = /^\/cards\/(\d{1,10})\.(jpg|json)$/.exec(request.url);
	try {
		if (file) {
			const data = await readFile(resolve(import.meta.dirname, file[0]));
			response.writeHead(200, { 'Content-Type': file[1] + '; charset=utf-8' }).end(data);
		} else if (card?.[2] === 'jpg') {
			const data = await readFile(resolve(assets, 'pics', card[1] + '.jpg'));
			response.writeHead(200, { 'Content-Type': 'image/jpeg' }).end(data);
		} else if (card) {
			response.writeHead(200, { 'Content-Type': 'application/json' }).end(JSON.stringify(cardTexts[card[1]] ?? {}));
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

const server = spawn(executable, [], { cwd: root, windowsHide: true, stdio: ['pipe', 'pipe', 'inherit'] });
server.on('error', error => console.error('启动对局服务失败', error.message));
server.stdin.on('error', error => console.error(error.message));
server.on('close', code => {
	web.close();
	// Chrome 可能仍保留尚未发送请求的预连接
	web.closeAllConnections();
	process.exitCode = code ?? 1;
});
server.stdin.write(JSON.stringify({ rooms: [room] }) + '\n');
const lines = createInterface({ input: server.stdout });
lines.on('line', line => {
	const { port } = JSON.parse(line);
	if (!port) {
		console.log('权威重放', line);
		return;
	}
	web.listen(0, '127.0.0.1', () => {
		const links = room.tickets.map((ticket, seat) => {
			const params = new URLSearchParams({ port, session: room.session, ticket });
			const link = 'http://127.0.0.1:' + web.address().port + '/#' + params;
			console.log(seat ? '后手' : '先手', link);
			return link;
		});
		console.log('输入 stop 结束并核对重放。');
		if (values.launcher && !values['no-browser']) openSeats(links);
	});
});
const input = createInterface({ input: process.stdin });
input.on('line', line => {
	if (line.trim() === 'stop') input.close();
});
input.on('close', () => server.stdin.end('stop\n'));
server.on('close', () => input.close());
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
