import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { existsSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import { createConnection } from 'node:net';
import { createInterface } from 'node:readline';
import { attach } from './seat.mjs';

// 从 Visual Studio 使用的入口启动,只凭控制台提供的两个地址进入同一局。
const scenario = process.argv[3];
const args = scenario ? ['--scenario', scenario, '--no-browser'] : ['--no-browser'];
const launcher = spawn(process.argv[2], args, { windowsHide: true, stdio: ['pipe', 'pipe', 'inherit'] });
const stopped = once(launcher, 'exit');
const lines = createInterface({ input: launcher.stdout })[Symbol.asyncIterator]();
const deadline = setTimeout(() => launcher.kill(), 20000);

async function readSeat(label) {
	const { value } = await lines.next();
	assert.ok(value?.startsWith(label + ' http://127.0.0.1:'));
	const url = new URL(value.slice(label.length + 1));
	const params = new URLSearchParams(url.hash.slice(1));
	assert.deepEqual([...params.keys()], ['port', 'token']);
	return { origin: url.origin, port: params.get('port'), token: params.get('token') };
}

try {
	const first = await readSeat('先手');
	const second = await readSeat('后手');
	assert.equal(first.origin, second.origin);
	assert.notEqual(first.port, second.port);
	assert.notEqual(first.token, second.token);
	for (const path of ['/', '/client.mjs', '/arena.mjs', '/arena.css', '/cards/8240199.json']) {
		const response = await fetch(first.origin + path);
		assert.equal(response.status, 200, path);
		assert.ok((await response.text()).length > 2);
	}

	const [left, right] = await Promise.all([first, second].map(attach));
	const opening = await left.receive();
	assert.equal(opening.view.viewer, 'first');
	assert.equal(opening.view.phase, 'main_1');
	assert.equal(opening.timing, 'auto');
	assert.ok(opening.options.every(item => !['normal_summon', 'set_summon'].includes(item.kind)));
	const guide = await (await fetch(first.origin + '/guide.json')).json();
	assert.equal((await fetch(first.origin + '/scenarios.mjs')).status, 404);
	let current = left;
	if (scenario) {
		assert.deepEqual(Object.keys(guide).sort(), ['steps', 'title']);
		assert.ok(guide.steps.length >= 3);
		const extra = { special: [], synchro: [44508094, 44508094], formula: [50091196, 44508094, 44508094] };
		const cards = state => state.view.zones.find(zone => zone.zone === 'extra_deck' && zone.player === 'first').cards;
		assert.deepEqual(cards(opening).map(card => card.code), extra[scenario]);
		assert.deepEqual(cards(await right.receive()), []);
		const texts = JSON.parse(await readFile(new URL('../assets/cards.zh-CN.json', import.meta.url), 'utf8'));
		const codes = opening.view.zones.flatMap(zone => zone.cards.map(card => card.code)).filter(Boolean);
		for (const code of new Set(codes)) {
			const url = first.origin + '/cards/' + code;
			const text = await (await fetch(url + '.json')).json();
			assert.ok(text.name && text.desc);
			assert.deepEqual(text, texts[code]);
			// 本机卡图硬链接不随仓库分发。
			const picture = new URL('../assets/pics/' + code + '.jpg', import.meta.url);
			if (existsSync(picture)) {
				const response = await fetch(url + '.jpg');
				assert.equal(response.headers.get('content-type'), 'image/jpeg');
				assert.deepEqual(Buffer.from(await response.arrayBuffer()), await readFile(picture));
			}
		}
	} else {
		assert.equal(guide, null);
		current = await checkDefault(left, right, opening, first, second);
	}

	// 浏览器保留预连接时也能正常停止
	const { hostname, port } = new URL(first.origin);
	const idle = createConnection({ host: hostname, port: Number(port) });
	await once(idle, 'connect');
	const closed = once(idle, 'close');
	launcher.stdin.end('stop\n');
	let replay;
	for await (const line of lines) {
		if (line.startsWith('权威重放 ')) {
			replay = JSON.parse(line.slice('权威重放 '.length));
		}
	}
	assert.equal((await stopped)[0], 0);
	await Promise.all([closed, right.closed, current.closed]);
	assert.deepEqual(replay, { session: 1, steps: scenario ? 3 : 8, errors: 0 });
	await assert.rejects(fetch(first.origin));
} finally {
	clearTimeout(deadline);
	if (launcher.exitCode === null) launcher.kill();
}

async function checkDefault(left, right, opening, first, second) {
	const wrong = await attach({ ...first, token: second.token });
	await wrong.closed;
	await assert.rejects(attach({ ...first, origin: 'http://127.0.0.1:1' }));

	const begin = { action: 'normal_summon', index: 0 };
	left.intent(opening, 'begin_summon', begin);
	const draft = await left.receive();
	assert.deepEqual(draft.draft.columns, [0, 1, 2, 3, 4]);
	left.intent(opening, 'select_column', { index: 2 });
	assert.deepEqual((await left.receive()).draft, draft.draft);
	const refreshed = await attach(first);
	await left.closed;
	let current = await refreshed.receive();
	assert.equal(current.draft, null);
	refreshed.intent(current, 'begin_summon', begin);
	refreshed.intent(await refreshed.receive(), 'cancel');
	current = await refreshed.receive();
	assert.equal(current.draft, null);
	assert.deepEqual(current.view, opening.view);
	const phase = state => state.options.filter(item => item.kind === 'advance_phase').map(item => item.destination);
	assert.deepEqual(phase(current), ['end']);
	refreshed.intent(current, 'choose', { index: current.options.findIndex(item => item.kind === 'advance_phase') });
	const next = await right.receive(state => !state.locked && state.view.turn_player === 'second' && state.view.phase === 'main_1');
	assert.equal(next.view.viewer, 'second');
	assert.deepEqual(phase(next), ['battle', 'end']);
	right.intent(next, 'begin_summon', { action: 'set_summon', index: 0 });
	const set = await right.receive();
	right.intent(set, 'select_column', { index: 2 });
	right.intent(set, 'select_column', { index: 2 });
	const after = await right.receive();
	assert.deepEqual(after.summonable, []);
	const monster = view => view.field.find(item => item.player === 'second' && item.zone === 'monster' && item.column === 2).card;
	assert.ok(monster(after.view).code);
	const opponent = await refreshed.receive(state => !state.locked && monster(state.view));
	assert.equal(monster(opponent.view).code, undefined);
	assert.equal(monster(opponent.view).position, 'face_down_defense');
	return refreshed;
}
