import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { createConnection } from 'node:net';
import { createInterface } from 'node:readline';
import { connect } from './socket.mjs';

// 从 Visual Studio 使用的入口启动,只凭控制台提供的两个地址进入同一局。
const launcher = spawn(process.argv[2], ['--no-browser'], { windowsHide: true, stdio: ['pipe', 'pipe', 'inherit'] });
const stopped = once(launcher, 'exit');
const lines = createInterface({ input: launcher.stdout })[Symbol.asyncIterator]();
const deadline = setTimeout(() => launcher.kill(), 20000);

async function readSeat(label) {
	const { value } = await lines.next();
	assert.ok(value?.startsWith(label + ' http://127.0.0.1:'));
	const url = new URL(value.slice(label.length + 1));
	const params = new URLSearchParams(url.hash.slice(1));
	return { origin: url.origin, port: params.get('port'), session: params.get('session'), ticket: params.get('ticket') };
}

try {
	const first = await readSeat('先手');
	const second = await readSeat('后手');
	assert.equal(first.origin, second.origin);
	assert.equal(first.port, second.port);
	assert.equal(first.session, second.session);
	assert.notEqual(first.ticket, second.ticket);
	for (const path of ['/', '/client.mjs', '/arena.mjs', '/arena.css', '/cards/8240199.json']) {
		const response = await fetch(first.origin + path);
		assert.equal(response.status, 200, path);
		assert.ok((await response.text()).length > 2);
	}

	const seats = await Promise.all([first, second].map(seat => connect(seat.port, seat.session, seat.ticket)));
	await Promise.all(seats.map(seat => seat.receive('bound')));
	async function checkPhase(phase) {
		const updates = await Promise.all(seats.map(seat => seat.receive('update')));
		assert.deepEqual(updates.map(update => update.view.viewer), ['first', 'second']);
		for (const [index, update] of updates.entries()) {
			assert.equal(update.view.phase, phase);
			seats[index].send('ack', { seq: update.seq });
		}
	}

	async function advance(seat, phase, destinations, index = 0) {
		await checkPhase(phase);
		const { options } = await seat.request('expand', { action: 'advance_phase' }, 'options');
		assert.deepEqual(options.candidates.map(item => item.destination), destinations);
		assert.ok((await seat.request('start', { catalog: options.id, index })).accepted);
	}

	await advance(seats[0], 'draw', ['standby']);
	await advance(seats[0], 'standby', ['main_1']);
	await advance(seats[0], 'main_1', ['end']);
	await advance(seats[0], 'end', ['end_turn']);
	await advance(seats[1], 'draw', ['standby']);
	await advance(seats[1], 'standby', ['main_1']);
	await advance(seats[1], 'main_1', ['battle', 'end'], 1);
	await checkPhase('end');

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
	await closed;
	assert.deepEqual(replay, { session: 1, steps: 8, errors: 0 });
	await assert.rejects(fetch(first.origin));
} finally {
	clearTimeout(deadline);
	if (launcher.exitCode === null) launcher.kill();
}
