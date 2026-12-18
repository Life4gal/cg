import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { createInterface } from 'node:readline';
import { connect } from './socket.mjs';

const sage = 8240199;
const stone = 71039903;
const rat = 97017120;
const rooms = [
	{ session: 200, tickets: ['sage-left', 'sage-right'], seed: 42, decks: [[stone, sage, stone, sage, stone, sage], Array(10).fill(rat)] },
	{ session: 201, tickets: ['rat-left', 'rat-right'], seed: 42, decks: [Array(10).fill(rat), Array(10).fill(rat)] },
];

async function play(port, room) {
	const session = String(room.session);
	const seats = await Promise.all(room.tickets.map(ticket => connect(port, session, ticket)));
	await Promise.all(seats.map(seat => seat.receive('bound')));
	let updates;
	let sequence = 0;

	async function advance() {
		updates = await Promise.all(seats.map(seat => seat.receive('update')));
		sequence++;
		for (const [index, message] of updates.entries()) {
			assert.equal(message.seq, String(sequence));
			assert.equal(message.pending_error, undefined);
			seats[index].send('ack', { seq: message.seq });
		}
	}

	async function act(index, action = 'advance_phase') {
		const seat = seats[index];
		const { options } = await seat.request('expand', { action }, 'options');
		assert.equal((await seat.request('start', { catalog: options.id, index: 0 })).accepted, true);
		await advance();
	}

	async function reply(index, indices) {
		assert.equal(updates[1 - index].pending, null);
		const decision = updates[index].pending.id;
		assert.equal((await seats[index].request('reply', { decision, indices })).accepted, true);
		await advance();
	}

	function trigger(index, code, event, location) {
		const player = index === 0 ? 'first' : 'second';
		const { pending } = updates[index];
		assert.equal(pending.player, player);
		assert.equal(pending.kind, 'trigger_order');
		assert.equal(pending.optional, true);
		assert.deepEqual(pending.candidates, [{ source: { player, ...location }, effect: { code, index: 0 }, event, chain_link: 0 }]);
		return pending;
	}

	await advance();
	await act(0);
	await act(0);
	await act(0, 'normal_summon');
	if (room.session === 200) {
		const pending = trigger(0, sage, 'normal_summon_success', { zone: 'monster', column: 0 });
		const invalid = { decision: pending.id, indices: [0, 0] };
		assert.equal((await seats[0].request('reply', invalid)).accepted, false);

		// 上次答复被拒绝,确认过的待答随新连接的同步消息恢复
		const previous = seats[0];
		seats[0] = await connect(port, session, room.tickets[0]);
		assert.equal((await seats[0].receive('bound')).acknowledged, String(sequence));
		await previous.closed;
		assert.deepEqual((await seats[0].receive('sync')).pending, pending);
		await reply(0, [0]);
		assert.equal(updates[0].pending.kind, 'deck_selection');
		assert.deepEqual(updates[0].pending.candidates, [stone]);
		assert.equal((await seats[0].request('reply', { decision: pending.id, indices: [0] })).accepted, false);
		await reply(0, [0]);
		const hand = updates[0].view.zones.find(zone => zone.player === 'first' && zone.zone === 'hand');
		assert.equal(hand.cards.filter(card => card.code === stone).length, 3);
	} else {
		await act(0);
		await act(0);
		await act(1);
		await act(1);
		await act(1, 'normal_summon');
		await act(1);
		await act(1, 'declare_attack');
		for (const index of [1, 0]) {
			trigger(index, rat, 'battle_destroyed', { zone: 'graveyard', index: 0 });
			await reply(index, []);
		}
		assert.equal(updates[0].view.phase, 'battle');
	}
	for (const [index, seat] of seats.entries()) {
		assert.equal(updates[index].status, 'idle');
		seat.close();
	}
}

const server = spawn(process.argv[2], [], { stdio: ['pipe', 'pipe', 'inherit'], windowsHide: true });
const stopped = once(server, 'exit');
const output = createInterface({ input: server.stdout })[Symbol.asyncIterator]();
const deadline = setTimeout(() => server.kill(), 20000);
try {
	server.stdin.write(JSON.stringify({ cards: process.argv[3], rooms }) + '\n');
	const { port } = JSON.parse((await output.next()).value);
	await Promise.all(rooms.map(room => play(port, room)));
	server.stdin.end('stop\n');
	for (const room of rooms) {
		const summary = JSON.parse((await output.next()).value);
		assert.deepEqual(summary, { session: room.session, steps: room.session === 200 ? 6 : 13, errors: 0 });
	}
	assert.equal((await stopped)[0], 0);
} finally {
	clearTimeout(deadline);
	if (server.exitCode === null) {
		server.kill();
	}
}
