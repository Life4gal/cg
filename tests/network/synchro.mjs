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
const effect = process.argv[5] === 'formula';
const guard = 21615956, servant = 32274490, rock = 13039848, formula = 50091196;
const materials = [guard, servant, rock, rock, guard, servant, rock, rock];
const room = effect ? {
	session: 1, tickets: ['left', 'right'], seed: 42,
	decks: [materials, Array(10).fill(rock)], extra_decks: [[formula, star, star], []],
} : { session: 1, tickets: ['left', 'right'], seed: 42, decks: [deck, deck], extra_decks: [[star, star], [star]] };
const zone = (state, name, player = 'first') => state.view.zones.find(z => z.player === player && z.zone === name);
const main = player => state => !state.locked && state.view.turn_player === player && state.view.phase === 'main_1';

async function summon(page, state, code) {
	const hand = zone(state, 'hand', state.view.viewer).cards;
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

async function active(left, right, seat) {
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
	const page = await attach(seat);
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
}

async function afterResolution(left, right, seat) {
	// 四次通召，先用两只1星出方程式。对方退出主要阶段时，用两只3星和方程式出星尘。
	const remaining = [rock, rock, guard, servant];
	let board;
	for (let turn = 0; turn < 4; ++turn) {
		const opening = await left.receive(main('first'));
		const hand = zone(opening, 'hand').cards;
		const next = remaining.findIndex(code => hand.some(card => card.code === code));
		assert.ok(next >= 0);
		board = await summon(left, opening, remaining.splice(next, 1)[0]);
		if (turn < 3) {
			end(left, board);
			end(right, await summon(right, await right.receive(main('second')), rock));
		}
	}
	const index = board.special_summonable.findIndex(card => zone(board, 'extra_deck').cards[card.index].code === formula);
	assert.ok(index >= 0);
	left.intent(board, 'begin_special_summon', { index });
	for (const code of [guard, servant]) {
		const step = await left.receive();
		const slot = step.draft.candidates[0];
		assert.equal(step.view.field.find(item => item.zone === slot.zone && item.column === slot.column && item.player === 'first').card.code, code);
		left.intent(step, 'toggle_input', { selected: false, index: 0 });
	}
	const ready = await left.receive();
	left.intent(ready, 'select_destination', { index: ready.draft.destinations.findIndex(slot => slot.zone === 'extra_monster') });
	left.intent(await left.receive(), 'select_position', { index: 0 });
	left.intent(await left.receive(), 'confirm');
	end(left, await left.receive());
	end(right, await right.receive(main('second')));
	const prompt = kind => state => !state.locked && state.pending?.kind === kind;
	const chain = await left.receive(prompt('chain_response'));
	assert.equal(chain.pending.has_hint, true);
	left.intent(chain, 'reply', { indices: [0] });
	const select = await left.receive(prompt('card_selection'));
	assert.deepEqual(select.pending.candidates.map(card => card.index), [0, 1]);
	left.intent(select, 'reply', { indices: [1] });
	const choice = await left.receive(prompt('synchro_material'));
	const { required, available } = choice.pending;
	assert.equal(choice.pending.card.index, 1);
	assert.equal(choice.pending.candidates[required].zone, 'extra_monster');
	assert.deepEqual(choice.pending.selected, [required]);
	assert.equal(available.length, 2);
	left.intent(choice, 'toggle_material', { index: required });
	const locked = await left.receive();
	assert.deepEqual(locked.pending, choice.pending);
	left.intent(locked, 'toggle_material', { index: available[0] });
	const one = await left.receive();
	assert.equal(one.pending.complete, false);
	left.intent(one, 'toggle_material', { index: available[0] });
	const undone = await left.receive();
	assert.deepEqual(undone.pending, choice.pending);
	left.intent(undone, 'toggle_material', { index: available[1] });
	await left.receive();
	const page = await attach(seat);
	await left.closed;
	let step = await page.receive(prompt('synchro_material'));
	assert.deepEqual(step.pending, choice.pending);
	for (const index of available.toReversed()) {
		page.intent(step, 'toggle_material', { index });
		step = await page.receive();
	}
	assert.equal(step.pending.complete, true);
	page.intent(step, 'confirm');
	const location = await page.receive(prompt('field_location'));
	assert.equal(location.pending.candidates.length, 7);
	assert.equal(zone(location, 'graveyard').count, 5);
	const seen = await right.receive(state => !state.locked && zone(state, 'graveyard').count === 5);
	assert.equal(seen.pending, null);
	assert.deepEqual(zone(seen, 'extra_deck').cards, []);
	assert.equal(zone(seen, 'extra_deck').count, 2);
	page.intent(location, 'reply', { indices: [6] });
	const position = await page.receive(prompt('monster_position'));
	assert.deepEqual(position.pending.location, location.pending.candidates[6]);
	const restored = await attach(seat);
	await page.closed;
	const resume = await restored.receive(prompt('monster_position'));
	assert.deepEqual(resume.pending, position.pending);
	restored.intent(resume, 'reply', { indices: [1] });
	for (const player of [restored, right]) {
		const after = await player.receive(state => !state.locked && state.view.field.some(slot => slot.card?.code === star));
		const landed = after.view.field.find(slot => slot.card?.code === star);
		assert.equal(landed.zone, 'extra_monster');
		assert.equal(landed.column, resume.pending.location.column);
		assert.equal(landed.card.position, 'face_up_defense');
		assert.deepEqual(zone(after, 'graveyard').cards.map(card => card.code), [guard, servant, formula, rock, rock]);
	}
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
	if (effect) await afterResolution(left, right, seats[0]);
	else await active(left, right, seats[0]);
	for (const host of hosts) host.stdin.end('stop\n');
	server.stdin.end('stop\n');
	const report = JSON.parse((await output.next()).value);
	assert.deepEqual(report, { session: 1, steps: effect ? 45 : 14, errors: 0 });
	assert.deepEqual(await stopped, children.map(() => [0, null]));
} finally {
	for (const child of children) if (child.exitCode === null) child.kill();
}
