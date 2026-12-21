import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { fileURLToPath } from 'node:url';
import { createInterface } from 'node:readline';
import { connect } from './socket.mjs';

const server = spawn(process.argv[2], [], { stdio: ['pipe', 'pipe', 'inherit'], windowsHide: true });
const stopped = once(server, 'exit');
const output = createInterface({ input: server.stdout })[Symbol.asyncIterator]();
const rooms = [100, 101, 102, 103].map(session => ({
	session,
	tickets: ['left-' + session, 'right-' + session],
	seed: 42,
	life_points: 1000,
	decks: [Array(10).fill(70500072), Array(10).fill(70500001)],
}));
const children = [];
const deadline = setTimeout(() => {
	server.kill();
	for (const child of children) {
		child.kill();
	}
}, 20000);

async function play(port, room, index) {
	const path = fileURLToPath(new URL('./client.mjs', import.meta.url));
	const player = index === 0 ? 'first' : 'second';
	const child = spawn(process.execPath, [path, port, room.session, room.tickets[index], player], { stdio: 'inherit', windowsHide: true });
	children.push(child);
	const [code] = await once(child, 'exit');
	assert.equal(code, 0);
}

async function interrupted(port) {
	const left = await connect(port, '103', 'left-103');
	await left.receive('bound');
	const path = fileURLToPath(new URL('./drop.mjs', import.meta.url));
	const child = spawn(process.execPath, [path, port, '103', 'right-103'], { stdio: 'inherit', windowsHide: true });
	children.push(child);
	const exit = once(child, 'exit');
	const opening = await left.receive('update');
	left.send('ack', { seq: opening.seq });
	assert.equal((await exit)[0], 0);
	const right = await connect(port, '103', 'right-103');
	assert.equal((await right.receive('bound')).acknowledged, '0');
	assert.equal((await right.receive('update')).seq, '1');
	right.send('ack', { seq: '1' });
	await right.receive('sync');
	right.close();
	await left.receive('closed');
	assert.equal((await left.closed)[0].code, 1000);
	const expired = await connect(port, '103', 'right-103');
	assert.equal((await expired.receive('error')).reason, 'invalid_binding');
}

async function slowConnection(port) {
	const invalid = await connect(port, '102', 'left-100');
	assert.equal((await invalid.receive('error')).reason, 'invalid_binding');
	const left = await connect(port, '102', 'left-102');
	await left.receive('bound');
	const right = await connect(port, '102', 'right-102');
	await right.receive('bound');
	const opening = await right.receive('update');
	right.send('ack', { seq: '2' });
	assert.equal((await right.receive('error')).reason, 'invalid_ack');
	for (let seq = 1; seq <= 5; ++seq) {
		const update = await left.receive('update');
		assert.equal(update.seq, String(seq));
		left.send('ack', { seq: update.seq });
		if (seq === 4) {
			assert.equal(update.pending.kind, 'field_location');
			assert.equal((await left.request('reply', { decision: update.pending.id, indices: [0] })).accepted, true);
			continue;
		}
		if (seq === 5) {
			const reply = { decision: update.pending.id, indices: [0] };
			assert.equal((await left.request('reply', reply)).reason, 'queue_full');
			await right.closed;
			const late = await connect(port, '102', 'right-102');
			assert.equal((await late.receive('bound')).acknowledged, '0');
			for (let i = 1; i <= 5; ++i) {
				const replay = await late.receive('update');
				assert.equal(replay.seq, String(i));
				if (i === 1) {
					assert.deepEqual(replay, opening);
				}
				if (i === 5) {
					assert.equal(replay.view.disclosures.length, 2);
				}
				late.send('ack', { seq: replay.seq });
			}
			await late.receive('sync');
			assert.equal((await left.request('reply', reply)).accepted, true);
			assert.equal((await left.receive('update')).seq, '6');
			assert.equal((await late.receive('update')).seq, '6');
			late.close();
			left.close();
			return;
		}
		const action = seq === 3
			? { kind: 'activate', ...update.actions.activations[0] }
			: { kind: 'advance_phase', destination: seq === 1 ? 'standby' : 'main_1' };
		const action_id = { session: update.session, revision: update.actions.revision };
		assert.equal((await left.request('start', { action_id, action })).accepted, true);
	}
}

try {
	server.stdin.write(JSON.stringify({ cards: process.argv[3], rooms, messages: 5, delivery_ms: 1500, reconnect_ms: 1000 }) + '\n');
	const { port } = JSON.parse((await output.next()).value);
	await Promise.all([
		...rooms.slice(0, 2).flatMap(room => [play(port, room, 0), play(port, room, 1)]),
		slowConnection(port),
		interrupted(port),
	]);
	server.stdin.end('stop\n');
	for (const room of rooms) {
		const summary = JSON.parse((await output.next()).value);
		assert.equal(summary.session, room.session);
		assert.equal(summary.errors, 0);
		assert.equal(summary.steps, ({ 102: 6, 103: 1 })[room.session] ?? 13);
		if (room.session < 102) {
			assert.equal(summary.winner, 1);
			assert.equal(summary.reason, 0);
			assert.equal(summary.life_points[0], 0);
		}
		console.log('Replay verified', summary);
	}
	assert.equal((await stopped)[0], 0);
} finally {
	clearTimeout(deadline);
	for (const child of children) {
		if (child.exitCode === null) {
			child.kill();
		}
	}
	if (server.exitCode === null) {
		server.kill();
	}
}
