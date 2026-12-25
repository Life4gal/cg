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
		const extra = { special: [], infinity: [], wonder: [], link: [], ip: [], synchro: [44508094, 44508094], formula: [50091196, 44508094, 44508094] };
		const cards = state => state.view.zones.find(zone => zone.zone === 'extra_deck' && zone.player === 'first').cards;
		assert.deepEqual(cards(opening).map(card => card.code), extra[scenario]);
		const waiting = await right.receive();
		assert.deepEqual(cards(waiting), []);
		if (scenario === 'link' || scenario === 'ip') {
			await checkLink(left, right, opening, waiting, second);
		} else if (scenario === 'infinity' || scenario === 'wonder') {
			await checkInfinity(left, right, opening, waiting, second);
		}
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
	const steps = { infinity: 30, link: 23, ip: 29, wonder: 35 };
	assert.deepEqual(replay, { session: 1, steps: steps[scenario] ?? (scenario ? 3 : 8), errors: 0 });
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

async function checkInfinity(left, right, opening, waiting, second) {
	const nova = 58069384, infinity = 10443957, cyber = 70095154;
	const extra = state => state.view.zones.find(zone => zone.zone === 'extra_deck' && zone.player === 'second').cards;
	const main = state => !state.locked && state.view.turn_player === 'second' && state.view.phase === 'main_1' && state.options.length;
	const question = kind => state => !state.locked && state.pending?.kind === kind;
	const choose = (seat, state, predicate) => {
		const index = state.options.findIndex(predicate);
		assert.ok(index >= 0);
		seat.intent(state, 'choose', { index });
	};
	const respond = async indices => left.intent(await left.receive(question('chain_response')), 'reply', { indices });
	assert.deepEqual(extra(opening), []);
	assert.deepEqual(extra(waiting).map(card => card.code), [nova, infinity, infinity]);
	const hand = state => state.view.zones.find(zone => zone.zone === 'hand' && zone.player === 'first').cards;
	choose(left, opening, item => item.kind === 'set_spell_trap' && hand(opening)[item.card.index].code === 41420027);
	choose(left, await left.receive(), item => item.kind === 'advance_phase' && item.destination === 'end');
	if (scenario === 'wonder') {
		const turn = await right.receive(main);
		const cards = turn.view.zones.find(zone => zone.zone === 'hand' && zone.player === 'second').cards;
		choose(right, turn, item => item.kind === 'set_spell_trap' && cards[item.card.index].code === 73860462);
	}
	choose(right, await right.receive(main), item => item.kind === 'activate');
	right.intent(await right.receive(question('field_location')), 'reply', { indices: [0] });
	await respond([]);
	const pick = await right.receive(question('card_selection'));
	assert.equal(pick.pending.candidates.length, 5);
	const codeAt = (state, card) => card.code ?? state.view.zones.find(zone => zone.player === card.player && zone.zone === card.zone).cards[card.index].code;
	const order = [4, 1, 3, 2, 0];
	right.intent(pick, 'reply', { indices: order });
	for (const index of order) {
		const location = await right.receive(question('field_location'));
		assert.equal(codeAt(location, location.pending.card), codeAt(pick, pick.pending.candidates[index]));
		right.intent(location, 'reply', { indices: [0] });
	}

	async function edit(state, kind, fields) {
		right.intent(state, kind, fields);
		const next = await right.receive();
		assert.equal(next.notice, '');
		return next;
	}
	async function select(state, count) {
		for (let i = 0; i < count; ++i) state = await edit(state, 'toggle_input', { selected: false, index: 0 });
		return state;
	}
	async function submit(state) {
		state = await edit(state, 'select_destination', { index: 0 });
		state = await edit(state, 'select_position', { index: 0 });
		right.intent(state, 'confirm');
	}
	const board = await right.receive(main);
	assert.deepEqual(board.special_summonable.map(item => extra(board)[item.index].code), [nova, infinity, infinity]);
	const initial = await edit(board, 'begin_special_summon', { index: 0 });
	assert.equal(initial.draft.method, 'xyz');
	await submit(await select(initial, 2));
	await respond([]);
	const both = await right.receive(main);
	assert.equal(both.special_summonable.length, 2);
	if (scenario === 'wonder') {
		choose(right, both, item => item.kind === 'advance_phase' && item.destination === 'end');
		const turn = await left.receive(state => !state.locked && state.view.turn_player === 'first' && state.view.phase === 'main_1' && state.options.length);
		choose(left, turn, item => item.kind === 'advance_phase' && item.destination === 'end');
		right.intent(await right.receive(question('chain_response')), 'reply', { indices: [0] });
		await respond([]);
		const targets = await right.receive(question('card_selection'));
		assert.deepEqual(targets.pending.candidates.map(card => card.index), [0, 1]);
		right.intent(targets, 'reply', { indices: [1] });
		const routes = await right.receive(question('xyz_procedure'));
		assert.equal(routes.pending.card.index, 1);
		assert.deepEqual(routes.pending.candidates.map(route => [route.overlay, route.count]), [[false, 3], [true, 1]]);
		right.intent(routes, 'reply', { indices: [1] });
		const material = await right.receive(question('xyz_material'));
		assert.deepEqual(material.pending.selected, []);
		assert.deepEqual(material.pending.available, [0]);
		const selected = await edit(material, 'toggle_material', { index: 0 });
		assert.ok(selected.pending.complete);
		assert.deepEqual((await edit(selected, 'toggle_material', { index: 0 })).pending, material.pending);
		const previous = right;
		right = await attach(second);
		await previous.closed;
		const restored = await right.receive(question('xyz_material'));
		assert.deepEqual(restored.pending, material.pending);
		right.intent(await edit(restored, 'toggle_material', { index: 0 }), 'confirm');
		right.intent(await right.receive(question('field_location')), 'reply', { indices: [0] });
		right.intent(await right.receive(question('monster_position')), 'reply', { indices: [1] });
		await respond([]);
		const landed = state => !state.locked && state.view.field.some(slot => slot.card?.code === infinity);
		for (const state of [await right.receive(landed), await left.receive(landed)]) {
			const host = state.view.field.find(slot => slot.card?.code === infinity);
			assert.equal(host.card.position, 'face_up_defense');
			assert.deepEqual(host.overlays.map(item => item.code), [cyber, cyber, nova]);
		}
		right.close();
		await right.closed;
		return;
	}
	const start = await edit(both, 'begin_special_summon', { index: 1 });
	assert.equal(start.draft.card.index, 1);
	const routes = start.draft.routes.map(route => route.method);
	assert.deepEqual(routes, ['xyz', 'xyz_overlay']);
	assert.equal(start.draft.method, undefined);
	const overlay = routes.indexOf('xyz_overlay'), standard = routes.indexOf('xyz');
	const regular = start.draft.routes[standard];
	const hosts = start.draft.routes[overlay];
	assert.equal(regular.count, 3);
	assert.equal(regular.candidates.length, 3);
	assert.equal(hosts.candidates.length, 1);
	const host = both.view.field.find(slot => slot.card?.code === nova);
	assert.equal(hosts.candidates[0].column, host.column);
	right.intent(start, 'select_route', { index: overlay, material: 1 });
	const rejected = await right.receive();
	assert.ok(rejected.notice);
	assert.deepEqual(rejected.draft, start.draft);
	const selected = await edit(rejected, 'select_route', { index: overlay, material: 0 });
	assert.deepEqual(selected.draft.selected, hosts.candidates);
	assert.ok(selected.draft.destinations.length);
	const undone = await edit(selected, 'undo');
	assert.deepEqual(undone.draft.routes, start.draft.routes);
	const first = await edit(undone, 'select_route', { index: standard, material: 2 });
	assert.deepEqual(first.draft.selected, [regular.candidates[2]]);
	assert.deepEqual(first.draft.candidates, regular.candidates.slice(0, 2));
	assert.deepEqual(first.draft.destinations, []);
	const reset = await edit(first, 'toggle_input', { selected: true, index: 0 });
	assert.deepEqual(reset.draft.routes, start.draft.routes);
	const cancelled = await edit(reset, 'cancel');
	assert.equal(cancelled.draft, null);
	assert.deepEqual(cancelled.view, both.view);
	const again = await edit(cancelled, 'begin_special_summon', { index: 0 });
	await submit(await select(await edit(again, 'select_route', { index: standard, material: 0 }), 2));
	await respond([0]);
	const retry = await right.receive(main);
	const remaining = await edit(retry, 'begin_special_summon', { index: 0 });
	assert.equal(remaining.draft.method, 'xyz_overlay');
	await submit(await select(remaining, 1));

	const landed = state => state.view.field.some(slot => slot.card?.code === infinity && slot.overlays?.at(-1)?.code === nova);
	const actor = await right.receive(state => main(state) && landed(state));
	const observer = await left.receive(landed);
	const refreshed = await attach(second);
	await right.closed;
	const synced = await refreshed.receive();
	for (const state of [actor, observer, synced]) {
		const host = state.view.field.find(slot => slot.card?.code === infinity);
		assert.deepEqual(host.overlays, [cyber, cyber, nova].map(code => ({ code, owner: 'second' })));
	}
	choose(refreshed, synced, item => item.kind === 'advance_phase' && item.destination === 'end');
	const nextTurn = await left.receive(state => !state.locked && state.view.turn_player === 'first' && state.view.phase === 'main_1' && state.options.length);
	choose(left, nextTurn, item => item.kind === 'activate' && hand(nextTurn)[item.card.index].code === 55144522);
	left.intent(await left.receive(question('field_location')), 'reply', { indices: [0] });
	const chain = await refreshed.receive(question('chain_response'));
	refreshed.intent(chain, 'reply', { indices: [0] });
	const pay = await refreshed.receive(question('overlay_selection'));
	const overlays = state => state.view.field.find(slot => slot.card?.code === infinity).overlays;
	assert.equal(overlays(pay).length, 3);
	assert.equal(pay.pending.candidates, undefined);
	const resumed = await attach(second);
	await refreshed.closed;
	const pending = await resumed.receive(question('overlay_selection'));
	assert.deepEqual(pending.pending, pay.pending);
	resumed.intent(pending, 'reply', { indices: [3] });
	const retryPayment = await resumed.receive(question('overlay_selection'));
	assert.ok(retryPayment.notice);
	assert.equal(overlays(retryPayment).length, 3);
	resumed.intent(retryPayment, 'reply', { indices: [1] });
	for (const seat of [left, resumed]) {
		const done = await seat.receive(state => !state.locked && landed(state) && overlays(state).length === 2);
		assert.deepEqual(overlays(done).map(card => card.code), [cyber, nova]);
		assert.equal(done.pending, null);
		if (seat === left) assert.equal(hand(done).length, hand(nextTurn).length - 1);
	}
	resumed.close();
	await resumed.closed;
}

async function checkLink(left, right, opening, waiting, second) {
	const talker = scenario === 'ip' ? 65741786 : 53413628, decode = 1861629, cyber = 70095154, ufo = 7602840;
	const extra = state => state.view.zones.find(zone => zone.zone === 'extra_deck' && zone.player === 'second').cards;
	const main = state => !state.locked && state.view.turn_player === 'second' && state.view.phase === 'main_1' && state.options.length;
	const question = kind => state => !state.locked && state.pending?.kind === kind;
	const choose = (seat, state, predicate) => {
		const index = state.options.findIndex(predicate);
		assert.ok(index >= 0);
		seat.intent(state, 'choose', { index });
	};
	const respond = async indices => left.intent(await left.receive(question('chain_response')), 'reply', { indices });
	assert.deepEqual(extra(opening), []);
	assert.deepEqual(extra(waiting).map(card => card.code), [talker, decode, decode]);
	choose(left, opening, item => item.kind === 'set_spell_trap');
	choose(left, await left.receive(), item => item.kind === 'advance_phase' && item.destination === 'end');
	const turn = await right.receive(main);
	const codeAt = (state, card) => card.code ?? state.view.zones.find(zone => zone.player === card.player && zone.zone === card.zone).cards[card.index].code;
	choose(right, turn, item => item.kind === 'activate' && codeAt(turn, item.card) === 70500079);
	right.intent(await right.receive(question('field_location')), 'reply', { indices: [0] });
	await respond([]);
	const pick = await right.receive(question('card_selection'));
	const codes = pick.pending.candidates.map(card => codeAt(pick, card));
	const indices = [cyber, ufo].flatMap(code => codes.flatMap((id, i) => id === code ? [i] : []));
	assert.equal(indices.length, 5);
	right.intent(pick, 'reply', { indices });
	for (const index of indices) {
		const location = await right.receive(question('field_location'));
		assert.equal(codeAt(location, location.pending.card), codes[index]);
		right.intent(location, 'reply', { indices: [0] });
	}

	async function edit(state, kind, fields) {
		right.intent(state, kind, fields);
		const next = await right.receive();
		assert.equal(next.notice, '');
		return next;
	}
	const begin = state => edit(state, 'begin_special_summon', { index: 0 });
	const toggle = (state, index, selected = false) => edit(state, 'toggle_input', { selected, index });
	const land = async (state, index) => {
		const ready = await edit(state, 'select_destination', { index });
		assert.equal(ready.draft.position, 'face_up_attack');
		assert.deepEqual(ready.draft.positions, ['face_up_attack']);
		return ready;
	};
	const board = await right.receive(main);
	assert.deepEqual(board.special_summonable.map(item => extra(board)[item.index].code), [talker, decode, decode]);
	const start = await begin(board);
	assert.equal(start.draft.method, 'link');
	assert.equal(start.draft.rating, 2);
	const two = await toggle(await toggle(start, 0), 0);
	assert.deepEqual(two.draft.destinations.map(slot => slot.column), [1, 3]);
	right.intent(await land(two, 1), 'confirm');
	await respond([]);
	const field = await right.receive(main);
	if (scenario === 'ip') {
		choose(right, field, item => item.kind === 'advance_phase' && item.destination === 'end');
		const turn = await left.receive(state => !state.locked && state.view.turn_player === 'first' && state.view.phase === 'main_1' && state.options.length);
		choose(left, turn, item => item.kind === 'advance_phase' && item.destination === 'end');
		right.intent(await right.receive(question('chain_response')), 'reply', { indices: [0] });
		const target = await right.receive(question('card_selection'));
		assert.deepEqual(target.pending.candidates.map(item => item.index), [0, 1]);
		right.intent(target, 'reply', { indices: [1] });
		const pending = await right.receive(question('link_material'));
		const { required, available } = pending.pending;
		assert.equal(pending.pending.card.index, 1);
		assert.deepEqual(pending.pending.selected, [required]);
		assert.equal(pending.pending.candidates[required].zone, 'extra_monster');
		assert.equal(available.length, 3);
		const select = (state, index) => edit(state, 'toggle_material', { index });
		const pair = await select(pending, available[0]);
		assert.ok(pair.pending.complete);
		assert.equal(pair.pending.available.length, 2);
		const triple = await select(pair, available[1]);
		assert.ok(triple.pending.complete);
		assert.deepEqual(triple.pending.available, []);
		assert.deepEqual((await select(triple, available[1])).pending, pair.pending);
		const previous = right;
		right = await attach(second);
		await previous.closed;
		const restored = await right.receive(question('link_material'));
		assert.deepEqual(restored.pending, pending.pending);
		right.intent(await select(restored, available[2]), 'confirm');
		const destination = await right.receive(question('field_location'));
		assert.deepEqual(destination.pending.candidates.map(slot => slot.column), [1, 3]);
		right.intent(destination, 'reply', { indices: [0] });
		await respond([]);
		const landed = state => !state.locked && state.view.field.some(slot => slot.card?.code === decode);
		for (const state of [await right.receive(landed), await left.receive(landed)]) {
			assert.equal(state.view.field.find(slot => slot.card?.code === decode).card.position, 'face_up_attack');
			assert.equal(state.view.field.filter(slot => slot.card?.code === ufo).length, 2);
		}
		right.close();
		await right.closed;
		return;
	}
	const trial = await begin(field);
	assert.equal(trial.draft.min, 2);
	assert.equal(trial.draft.max, 3);
	const host = trial.draft.candidates.findIndex(slot => slot.zone === 'extra_monster');
	const partial = await toggle(await toggle(trial, host), 0);
	assert.equal(partial.draft.candidates.length, 2);
	assert.deepEqual(partial.draft.destinations.map(slot => slot.column), [1, 3]);
	const third = await toggle(partial, 0);
	assert.equal(third.draft.selected.length, 3);
	const ready = await land(third, 1);
	const undone = await edit(ready, 'undo');
	assert.equal(undone.draft.destination, undefined);
	const removed = await toggle(undone, 2, true);
	assert.deepEqual(removed.draft, partial.draft);
	const cancelled = await edit(removed, 'cancel');
	assert.deepEqual(cancelled.view, field.view);
	await toggle(await begin(cancelled), host);
	const previous = right;
	right = await attach(second);
	await previous.closed;
	const refreshed = await right.receive();
	assert.equal(refreshed.draft, null);
	assert.deepEqual(refreshed.view, field.view);
	let group = await begin(refreshed);
	for (let i = 0; i < 3; ++i) group = await toggle(group, group.draft.candidates.findIndex(slot => slot.zone === 'monster'));
	assert.deepEqual(group.draft.destinations, [{ player: 'second', zone: 'monster', column: 1 }]);
	right.intent(await land(group, 0), 'confirm');
	await respond([0]);
	const retry = await right.receive(main);
	assert.equal(extra(retry).length, 1);
	const rat = retry.summonable.findIndex(card => codeAt(retry, card) === 97017120);
	assert.ok(rat >= 0);
	const normal = await edit(retry, 'begin_summon', { action: 'normal_summon', index: rat });
	right.intent(normal, 'select_column', { index: 0 });
	const again = await begin(await right.receive(main));
	const last = await toggle(await toggle(again, 0), 0);
	right.intent(await land(last, 0), 'confirm');
	const landed = state => state.view.field.some(slot => slot.card?.code === decode && slot.zone === 'extra_monster');
	for (const state of [await right.receive(landed), await left.receive(landed)]) {
		const slot = state.view.field.find(entry => entry.card?.code === decode);
		assert.deepEqual(slot.link_marker, ['top', 'bottom_right', 'bottom_left']);
		assert.equal(slot.card.position, 'face_up_attack');
	}
	right.close();
	await right.closed;
}
