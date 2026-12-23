import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { createInterface } from 'node:readline';
import { attach } from './seat.mjs';

const options = { windowsHide: true, stdio: ['pipe', 'pipe', 'inherit'] };
const server = spawn(process.argv[2], [], options);
const hosts = ['first', 'second'].map(() => spawn(process.argv[3], [], options));
const children = [server, ...hosts];
const stopped = Promise.all(children.map(child => once(child, 'exit')));
const output = createInterface({ input: server.stdout })[Symbol.asyncIterator]();
const tuner = 87979586, other = 43096270, star = 44508094;
const deck = [tuner, other, tuner, other, tuner, other];
const room = { session: 1, tickets: ['left', 'right'], seed: 42, decks: [deck, deck], extra_decks: [[star, star], [star]] };
const zone = (state, name) => state.view.zones.find(z => z.player === 'first' && z.zone === name);
const main = player => state => !state.locked && state.view.turn_player === player && state.view.phase === 'main_1';

async function summon(page, state, code) {
	const hand = zone(state, 'hand').cards;
	const index = state.summonable.findIndex(item => hand[item.index].code === code);
	assert.ok(index >= 0);
	page.intent(state, 'begin_summon', { action: 'normal_summon', index });
	page.intent(await page.receive(), 'select_column', { index: 0 });
	return page.receive();
}

function end(page, state) {
	const index = state.options.findIndex(item => item.kind === 'advance_phase' && item.destination === 'end');
	assert.ok(index >= 0);
	page.intent(state, 'choose', { index });
}

try {
	server.stdin.write(JSON.stringify({ cards: process.argv[4], rooms: [room] }) + '\n');
	const { port } = JSON.parse((await output.next()).value);
	const seats = await Promise.all(hosts.map(async (host, i) => {
		const origin = 'http://127.0.0.1:3000', token = room.tickets[i] + '-page';
		const local = createInterface({ input: host.stdout })[Symbol.asyncIterator]();
		const player = i ? 'second' : 'first';
		host.stdin.write(JSON.stringify({ port, session: 1, ticket: room.tickets[i], player, origin, token }) + '\n');
		return { port: JSON.parse((await local.next()).value).port, origin, token };
	}));
	const [left, right] = await Promise.all(seats.map(attach));
	const opening = await left.receive(main('first'));
	assert.deepEqual(opening.special_summonable, []);
	end(left, await summon(left, opening, tuner));
	end(right, await right.receive(main('second')));
	const before = await summon(left, await left.receive(main('first')), other);
	assert.equal(before.special_summonable.length, 2);
	const waiting = await right.receive(state => !state.locked && state.view.field.filter(slot => slot.card).length === 2);
	assert.deepEqual(zone(waiting, 'extra_deck').cards, []);
	const begin = { index: 1 };
	left.intent(before, 'begin_special_summon', begin);
	const choose = await left.receive();
	assert.equal(choose.draft.card.index, 1);
	assert.equal(choose.draft.candidates.length, 1);
	left.intent(choose, 'toggle_input', { selected: false, index: 0 });
	const one = await left.receive();
	assert.equal(one.draft.selected.length, 1);
	left.intent(one, 'cancel');
	const cancelled = await left.receive();
	assert.deepEqual(cancelled.view, before.view);
	left.intent(cancelled, 'begin_special_summon', begin);
	await left.receive();
	const page = await attach(seats[0]);
	await left.closed;
	const restored = await page.receive();
	assert.equal(restored.draft, null);
	assert.deepEqual(restored.view, before.view);
	page.intent(restored, 'begin_special_summon', begin);
	for (const column of [0, 1]) {
		const step = await page.receive();
		assert.equal(step.draft.candidates[0].column, column);
		page.intent(step, 'toggle_input', { selected: false, index: 0 });
	}
	const complete = await page.receive();
	assert.equal(complete.draft.destinations.length, 7);
	assert.equal(complete.draft.destinations[6].zone, 'extra_monster');
	page.intent(complete, 'select_destination', { index: 6 });
	page.intent(await page.receive(), 'select_position', { index: 1 });
	const ready = await page.receive();
	assert.equal(ready.draft.position, 'face_up_defense');
	page.intent(ready, 'confirm');
	for (const seat of [page, right]) {
		// 对手在两张素材上场后的下一次更新就应是同调结果。
		const after = await seat.receive();
		assert.equal(zone(after, 'extra_deck').count, 1);
		assert.deepEqual(zone(after, 'extra_deck').cards.map(card => card.code), seat === page ? [star] : []);
		assert.deepEqual(zone(after, 'graveyard').cards.map(card => card.code), [tuner, other]);
		const monster = after.view.field.find(slot => slot.card?.code === star);
		assert.equal(monster.zone, 'extra_monster');
		assert.equal(monster.card.position, 'face_up_defense');
		assert.equal(monster.card.controller, 'first');
	}
	for (const host of hosts) host.stdin.end('stop\n');
	server.stdin.end('stop\n');
	const report = JSON.parse((await output.next()).value);
	assert.deepEqual(report, { session: 1, steps: 14, errors: 0 });
	assert.deepEqual(await stopped, children.map(() => [0, null]));
} finally {
	for (const child of children) if (child.exitCode === null) child.kill();
}
