import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { createInterface } from 'node:readline';
import { connect } from './socket.mjs';
import { attach } from './seat.mjs';

const options = { windowsHide: true, stdio: ['pipe', 'pipe', 'inherit'] };
const server = spawn(process.argv[2], [], options);
const host = spawn(process.argv[3], [], options);
const stopped = Promise.all([once(server, 'exit'), once(host, 'exit')]);
const output = createInterface({ input: server.stdout })[Symbol.asyncIterator]();
const local = createInterface({ input: host.stdout })[Symbol.asyncIterator]();
const room = { session: 1, tickets: ['left', 'right'], seed: 42, decks: [Array(10).fill(70500072), Array(10).fill(70500001)] };
const origin = 'http://127.0.0.1:3000';
const token = 'page';
try {
	server.stdin.write(JSON.stringify({ cards: process.argv[4], rooms: [room] }) + '\n');
	const { port } = JSON.parse((await output.next()).value);
	host.stdin.write(JSON.stringify({ port, session: 1, ticket: 'left', player: 'first', origin, token }) + '\n');
	const seat = { port: JSON.parse((await local.next()).value).port, origin, token };
	const right = await connect(port, '1', 'right');
	await right.receive('bound');
	const page = await attach(seat);
	const main = await page.receive();
	page.intent(main, 'timing', { mode: 'off' });
	const active = await page.receive();
	page.intent(active, 'choose', { index: active.options.findIndex(item => item.kind === 'activate' && item.card.index === 1) });
	const column = await page.receive();
	assert.equal(column.pending.kind, 'field_location');
	page.intent(column, 'reply', { indices: [2] });
	const display = await page.receive(state => state.display);
	assert.equal(display.display, '5');
	assert.equal(display.locked, true);
	assert.equal(display.view.disclosures.length, 1);
	for (let seq = 1; seq <= 5; seq++) {
		const message = await right.receive('update');
		assert.equal(message.view.disclosures.length, seq === 5 ? 2 : 0);
		right.send('ack', { seq: message.seq });
	}

	// 先替换页面再中断对局连接,确认服务端还保留未展示的原投递
	const refreshed = await attach(seat);
	await page.closed;
	const replay = await refreshed.receive(state => state.display);
	assert.equal(replay.timing, 'off');
	assert.deepEqual(replay.view.disclosures, display.view.disclosures);
	const takeover = await connect(port, '1', 'left');
	assert.equal((await takeover.receive('bound')).acknowledged, '4');
	assert.equal((await takeover.receive('update')).seq, '5');
	await takeover.closed;
	const recovery = await refreshed.receive(state => state.notice.includes('恢复') && state.display);
	assert.equal(recovery.locked, true);
	refreshed.send({ type: 'shown', display: '5' });
	const pending = await refreshed.receive();
	assert.equal(pending.display, undefined);
	assert.equal(pending.view.disclosures, undefined);
	assert.equal(pending.pending.kind, 'card_selection');
	refreshed.intent(pending, 'reply', { indices: [] });
	const retry = await refreshed.receive();
	assert.ok(retry.notice);
	assert.deepEqual(retry.pending, pending.pending);
	refreshed.intent(retry, 'reply', { indices: [2] });
	assert.equal((await refreshed.receive()).pending, null);
	assert.equal((await right.receive('update')).seq, '6');
	right.close();
	host.stdin.end('stop\n');
	server.stdin.end('stop\n');
	assert.deepEqual(JSON.parse((await output.next()).value), { session: 1, steps: 6, errors: 0 });
	assert.deepEqual(await stopped, [[0, null], [0, null]]);
} finally {
	if (host.exitCode === null) host.kill();
	if (server.exitCode === null) server.kill();
}
