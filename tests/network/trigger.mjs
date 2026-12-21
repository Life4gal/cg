import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { createInterface } from 'node:readline';
import { connect } from './socket.mjs';

const sage = 8240199;
const stone = 71039903;
const rat = 97017120;
const one = 2295440;
const players = ['first', 'second'];
const mixedDeck = [stone, one, stone, one, stone, one];
const pot = 55144522;
const cyclone = 5318639;
const rush = 70046172;
const moon = 14087893;
const torrent = 53582587;
const blue = 89631139;
const alternative = 38517737;
const cyber = 70095154;
const judgment = 41420027;
const summonTrap = 75025112;
const summonDeck = [summonTrap, rat, rat, rat, rat];
const timingDeck = [sage, stone, one, rush, pot, blue, 83764718, 33508719, rush, sage, stone, one, blue, rush, stone, sage];
const scenarios = [
	{ session: 200, name: 'sage', deck: [stone, sage, stone, sage, stone, sage], steps: 6 },
	{ session: 201, name: 'pass', deck: Array(10).fill(rat), steps: 13 },
	{ session: 202, name: 'battle', deck: Array(10).fill(rat), steps: 17 },
	{ session: 203, name: 'hand', deck: mixedDeck, steps: 9 },
	{ session: 204, name: 'deck', deck: mixedDeck, steps: 9 },
	{ session: 205, name: 'chain', deck: [...Array(4).fill(pot), ...Array(4).fill(cyclone)], steps: 9 },
	{ session: 206, name: 'moon', deck: [rush, moon, rush, moon, rush, moon], steps: 11 },
	{ session: 207, name: 'torrent', deck: [rush, torrent, rush, torrent, rush, torrent], steps: 11 },
	{ session: 208, name: 'stone', deck: Array(10).fill(rat), second: timingDeck, steps: 22 },
	{ session: 209, name: 'end', deck: [rat, cyclone, rat, moon, rat, rat], second: Array(10).fill(cyclone), steps: 17 },
	{ session: 210, name: 'last-column', deck: [pot, ...Array(7).fill(torrent)], steps: 9 },
	{ session: 211, name: 'summon-set', deck: summonDeck, steps: 13 },
	{ session: 212, name: 'summon-chain', deck: summonDeck, second: Array(10).fill(pot), steps: 14 },
	{ session: 213, name: 'direct-set', deck: Array(10).fill(rat), steps: 4 },
	{ session: 214, name: 'special', deck: [judgment, rat, judgment, rat, judgment, rat], second: [alternative, blue, cyber, alternative, blue, cyber], steps: 13 },
];
const rooms = scenarios.map(({ session, name, deck, second }) => ({
	session, tickets: [name + '-left', name + '-right'], seed: 42, decks: [deck, second ?? Array(10).fill(rat)],
	extra_decks: [[23995346], [23995346, 23995346]],
}));

function zone(view, player, name) {
	return view.zones.find(entry => entry.player === player && entry.zone === name);
}

async function play(port, room, scenario) {
	const session = String(room.session);
	const seats = await Promise.all(room.tickets.map(ticket => connect(port, session, ticket)));
	await Promise.all(seats.map(seat => seat.receive('bound')));
	let updates;
	let sequence = 0;

	async function advance(revealed = []) {
		updates = await Promise.all(seats.map(seat => seat.receive('update')));
		sequence++;
		for (const [index, message] of updates.entries()) {
			assert.equal(message.seq, String(sequence));
			assert.equal(message.pending_error, undefined);
			if (message.status === 'idle' && message.view.turn_player === players[index]) {
				assert.equal(typeof message.actions.revision, 'string');
			} else {
				assert.equal(message.actions, null);
			}
			assert.deepEqual(message.view.disclosures, revealed[index] ?? []);
			for (const player of players) {
				assert.deepEqual(zone(message.view, player, 'deck').cards, []);
				const extra = zone(message.view, player, 'extra_deck');
				assert.equal(extra.count, room.extra_decks[players.indexOf(player)].length);
				if (player === players[index]) {
					assert.deepEqual(extra.cards.map(card => card.code), room.extra_decks[index]);
				} else {
					assert.deepEqual(extra.cards, []);
				}
			}
			assert.deepEqual(zone(message.view, players[1 - index], 'hand').cards, []);
			seats[index].send('ack', { seq: message.seq });
		}
	}

	async function act(index, kind = 'advance_phase', choice) {
		const { view, actions } = updates[index];
		const action_id = { session, revision: actions.revision };
		const player = players[index];
		const hand = zone(view, player, 'hand').cards;
		const action = { kind };
		if (kind === 'advance_phase') {
			const next = { draw: 'standby', standby: 'main_1', main_1: view.turn_id === 1 ? 'end' : 'battle', battle: 'main_2', main_2: 'end', end: 'end_turn' };
			action.destination = choice ?? next[view.phase];
		} else if (kind === 'activate') {
			const effect = actions.activations.find(entry => choice === undefined || entry.effect.code === choice);
			assert.ok(effect);
			Object.assign(action, effect);
		} else if (kind === 'declare_attack') {
			action.attacker = { player, zone: 'monster', column: 0 };
			action.target = { player: players[1 - index], zone: 'monster', column: 0 };
		} else {
			const normal = kind === 'normal_summon';
			const source = hand.findIndex(({ code }, i) => (choice === undefined || choice === code) &&
				(normal ? actions.normal_summons[i].some(rule => rule.tributes === 0) : actions.set_zones[i] === 'spell_trap'));
			assert.ok(source >= 0);
			action.card = { player, zone: 'hand', index: source };
			const zoneName = normal ? 'monster' : 'spell_trap';
			const { column } = view.field.find(slot => slot.player === player && slot.zone === zoneName && !slot.card);
			if (normal) Object.assign(action, { column, tributes: [] });
			else action.placement = { zone: zoneName, column, position: 'face_down_defense' };
		}
		assert.equal((await seats[index].request('start', { action_id, action })).accepted, true);
		await advance();
	}

	function question(index, kind) {
		assert.equal(updates[1 - index].pending, null);
		const { pending } = updates[index];
		assert.equal(pending.player, players[index]);
		assert.equal(pending.kind, kind);
		return pending;
	}

	async function reconnect(index) {
		const previous = seats[index];
		const { pending } = updates[index];
		if (pending) {
			// 同一连接先收到拒绝,确保之前的确认已经生效,非法答复也保留原问题
			const invalid = { decision: pending.id, indices: [0, 0] };
			assert.equal((await previous.request('reply', invalid)).accepted, false);
		}
		seats[index] = await connect(port, session, room.tickets[index]);
		assert.equal((await seats[index].receive('bound')).acknowledged, String(sequence));
		await previous.closed;
		const sync = await seats[index].receive('sync');
		assert.deepEqual(sync.pending, pending);
		assert.deepEqual(sync.actions, updates[index].actions);
		assert.deepEqual(sync.view, { ...updates[index].view, disclosures: [] });
	}

	async function reply(index, indices) {
		const decision = updates[index].pending.id;
		assert.equal((await seats[index].request('reply', { decision, indices })).accepted, true);
		await advance();
	}

	function trigger(index, code, event, location) {
		const player = players[index];
		const pending = question(index, 'trigger_order');
		assert.equal(pending.optional, true);
		assert.deepEqual(pending.candidates, [{ source: { player, ...location }, effect: { code, index: 0 }, event, chain_link: 0 }]);
		return pending;
	}

	function placement(index, area, columns = [0, 1, 2, 3, 4]) {
		const pending = question(index, 'field_location');
		assert.deepEqual(pending.candidates, columns.map(column => ({ player: players[index], zone: area, column })));
		return pending;
	}

	function checkSpells(expected) {
		for (const { view } of updates) {
			const spells = view.field.filter(slot => slot.player === 'first' && slot.zone === 'spell_trap' && slot.card);
			assert.deepEqual(spells.map(slot => [slot.column, slot.card.code]), expected);
		}
	}

	function checkMonster(player, column, code, position) {
		for (const { view } of updates) {
			const slot = view.field.find(entry => entry.zone === 'monster' && entry.player === player && entry.column === column);
			assert.deepEqual(slot.card, { owner: player, controller: player, code, position });
		}
	}

	async function summonSage() {
		await act(0, 'normal_summon');
		const pending = trigger(0, sage, 'normal_summon_success', { zone: 'monster', column: 0 });
		await reconnect(0);
		await reply(0, [0]);
		assert.deepEqual(question(0, 'card_selection').candidates, [{ zone: 'deck', code: stone }]);
		assert.equal((await seats[0].request('reply', { decision: pending.id, indices: [0] })).accepted, false);
		await reply(0, [0]);
		const hand = zone(updates[0].view, 'first', 'hand');
		assert.equal(hand.cards.filter(card => card.code === stone).length, 3);
	}

	async function battle(activate) {
		await act(0, 'normal_summon');
		await act(0);
		await act(0);
		await act(1);
		await act(1);
		await act(1, 'normal_summon');
		await act(1);
		await act(1, 'declare_attack');
		for (const index of [1, 0]) {
			trigger(index, rat, 'battle_destroyed', { zone: 'graveyard', index: 0 });
			await reply(index, activate ? [0] : []);
		}
		if (activate) {
			for (const index of [0, 1]) {
				const search = question(index, 'card_selection');
				assert.deepEqual(search.candidates, Array(5 - index).fill({ zone: 'deck', code: rat }));
				await reply(index, [1]);
				assert.deepEqual(placement(index, 'monster').card, { zone: 'deck', code: rat });
				await reconnect(index);
				const column = index === 0 ? 1 : 3;
				await reply(index, [column]);
				checkMonster(players[index], column, rat, 'face_up_attack');
			}
		}
		assert.equal(updates[0].view.phase, 'battle');
	}

	async function chain() {
		await act(0, 'activate', pot);
		placement(0, 'spell_trap');
		await reply(0, [2]);
		checkSpells([[2, pot]]);
		const response = question(0, 'chain_response');
		assert.equal(response.length, 1);
		assert.equal(response.has_hint, false);
		assert.equal(response.candidates[0].effect.code, cyclone);
		await reply(0, [0]);
		placement(0, 'spell_trap', [0, 1, 3, 4]);
		checkSpells([[2, pot]]);
		await reconnect(0);
		await reply(0, [2]);
		checkSpells([[2, pot], [3, cyclone]]);
		question(0, 'card_selection');
		await reply(0, [0]);
		question(0, 'chain_response');
		await reply(0, []);
		checkSpells([]);
	}

	async function lastColumn() {
		for (let i = 0; i < 4; i++) await act(0, 'set_spell_trap', torrent);
		const before = updates;
		await act(0, 'activate', pot);
		const pending = placement(0, 'spell_trap', [4]);
		assert.deepEqual(pending.card, { player: 'first', zone: 'hand', index: 0 });
		for (const [i, { view }] of updates.entries()) assert.deepEqual(view, before[i].view);
		await reconnect(0);
		assert.equal((await seats[0].request('reply', { decision: pending.id, indices: [4] })).accepted, false);
		await reply(0, [0]);
		assert.equal((await seats[0].request('reply', { decision: pending.id, indices: [0] })).accepted, false);
		for (const { view } of updates) {
			assert.equal(zone(view, 'first', 'hand').count, 2);
			assert.deepEqual(zone(view, 'first', 'graveyard').cards.map(card => card.code), [pot]);
		}
	}

	async function summonResponse(trap) {
		await act(0, 'set_spell_trap', rush);
		await act(0, 'set_spell_trap', trap);
		await act(0);
		await act(0);
		await act(1);
		await act(1);
		await act(1, 'normal_summon');
		const response = question(0, 'chain_response');
		assert.equal(response.length, 0);
		assert.equal(response.has_hint, true);
		assert.deepEqual(response.candidates.map(item => item.effect.code), [rush, trap]);
		await reconnect(0);
		await reply(0, []);
		assert.equal((await seats[0].request('reply', { decision: response.id, indices: [] })).accepted, false);
	}

	async function specialSummon() {
		await act(0, 'set_spell_trap', judgment);
		await act(0, 'normal_summon', rat);
		await act(0);
		await act(0);
		await act(1);
		await act(1);

		const card = index => ({ player: 'second', zone: 'hand', index });
		function request(code, column) {
			const { revision, special_summons } = updates[1].actions;
			const { hand_index, route, selection } = special_summons.find(item => item.route.code === code);
			assert.deepEqual(route, { kind: code === alternative ? 'rule' : 'effect', code, index: 0 });
			const hand = zone(updates[1].view, 'second', 'hand').cards;
			assert.equal(hand[hand_index].code, code);
			if (code === alternative) {
				assert.equal(selection.min, 1);
				assert.equal(selection.max, 1);
				assert.deepEqual(selection.candidates.map(index => hand[index].code), [blue, blue]);
			} else {
				assert.equal(selection, undefined);
			}
			return {
				action_id: { session, revision },
				action: { kind: 'special_summon',
					card: card(hand_index), route, inputs: selection ? [[card(selection.candidates[1])]] : [], player: 'self',
					placement: { zone: 'monster', column, position: 'face_up_defense' },
				},
			};
		}

		const attempt = request(alternative, 2);
		assert.equal((await seats[0].request('start', attempt)).accepted, false);
		const invalid = { ...attempt.action, inputs: [[card(6)]] };
		assert.equal((await seats[1].request('start', { ...attempt, action: invalid })).accepted, false);
		await reconnect(1);
		assert.equal((await seats[1].request('start', attempt)).accepted, true);
		await advance([[{ cards: [blue] }]]);
		checkMonster('second', 2, alternative, 'face_up_defense');
		const response = question(0, 'chain_response');
		assert.equal(response.has_hint, true);
		assert.deepEqual(response.candidates.map(item => item.effect.code), [judgment]);
		await reconnect(0);
		await reply(0, [0]);
		assert.deepEqual(zone(updates[1].view, 'second', 'graveyard').cards.map(item => item.code), [alternative]);
		assert.equal((await seats[1].request('start', attempt)).accepted, false);
		assert.equal((await seats[1].request('start', request(cyber, 1))).accepted, true);
		await advance();
		checkMonster('second', 1, cyber, 'face_up_defense');
		assert.equal((await seats[1].request('start', request(alternative, 2))).accepted, true);
		await advance([[{ cards: [blue] }]]);
		checkMonster('second', 2, alternative, 'face_up_defense');
		assert.deepEqual(updates[1].actions.special_summons, []);
	}

	async function additionalSummon(setting) {
		await act(0, 'set_spell_trap', summonTrap);
		await act(0);
		await act(0);
		await act(1);
		await act(1);
		if (setting) {
			// 对方请求退出主要阶段,Auto 应提示该陷阱
			await act(1, 'advance_phase', 'end');
		} else {
			await act(1, 'activate', pot);
			placement(1, 'spell_trap');
			await reply(1, [2]);
		}
		const response = question(0, 'chain_response');
		assert.equal(response.length, setting ? 0 : 1);
		assert.equal(response.has_hint, setting);
		assert.deepEqual(response.candidates.map(item => item.effect.code), [summonTrap]);
		await reply(0, [0]);
		const pick = question(0, 'card_selection');
		assert.equal(pick.min, 1);
		assert.equal(pick.max, 1);
		assert.equal(pick.candidates.length, 4);
		await reconnect(0);
		await reply(0, [2]);
		const position = question(0, 'monster_position');
		assert.deepEqual(position.card, pick.candidates[2]);
		assert.deepEqual(position.candidates, ['face_up_attack', 'face_down_defense']);
		checkSpells([[0, summonTrap]]);
		await reconnect(0);
		await reply(0, [setting ? 1 : 0]);
		assert.deepEqual(placement(0, 'monster').card, position.card);
		checkSpells(setting ? [] : [[0, summonTrap]]);
		await reconnect(0);
		await reply(0, [3]);
		checkSpells([]);
		for (const [index, { view }] of updates.entries()) {
			const slot = view.field.find(item => item.zone === 'monster' && item.player === 'first' && item.column === 3);
			assert.equal(slot.card.position, setting ? 'face_down_defense' : 'face_up_attack');
			assert.equal(slot.card.code, setting && index === 1 ? undefined : rat);
			assert.equal(view.phase, 'main_1');
			assert.equal(zone(view, 'second', 'hand').count, setting ? 6 : 7);
		}
	}

	async function endTiming() {
		await act(0, 'set_spell_trap', cyclone);
		await act(0, 'set_spell_trap', moon);
		await act(0);
		await act(0);
		async function passCyclone(index, phase, hint) {
			const response = question(index, 'chain_response');
			assert.equal(updates[index].view.phase, phase);
			assert.equal(response.length, 0);
			assert.equal(response.has_hint, hint);
			assert.ok(response.candidates.length > 0);
			assert.ok(response.candidates.every(item => item.effect.code === cyclone));
			await reply(index, []);
		}
		for (const phase of ['draw', 'standby']) {
			await passCyclone(1, phase, false);
			await passCyclone(0, phase, false);
			await act(1);
		}
		await act(1, 'advance_phase', 'end');
		await passCyclone(0, 'main_1', false);
		await passCyclone(1, 'end', false);
		await passCyclone(0, 'end', true);
	}

	async function stoneTiming() {
		await act(0);
		await act(0);
		await act(1);
		await act(1);
		await act(1, 'activate', one);
		placement(1, 'spell_trap');
		await reply(1, [4]);
		const hand = zone(updates[1].view, 'second', 'hand').cards;
		const cost = question(1, 'card_selection').candidates.findIndex(item => hand[item.index].code === stone);
		assert.ok(cost >= 0);
		await reply(1, [cost]);
		const target = question(1, 'card_selection').candidates.findIndex(item => item.code === sage);
		assert.ok(target >= 0);
		await reply(1, [target]);
		placement(1, 'monster');
		await reply(1, [0]);
		question(1, 'monster_position');
		await reply(1, [0]);

		async function passRush(length) {
			const response = question(1, 'chain_response');
			assert.equal(response.length, length);
			assert.equal(response.has_hint, false);
			assert.deepEqual(response.candidates.map(item => item.effect.code), [rush, rush]);
			await reply(1, []);
		}
		await passRush(0);
		await act(1, 'advance_phase', 'end');
		const response = question(1, 'chain_response');
		assert.equal(response.has_hint, true);
		assert.equal(response.length, 0);
		assert.deepEqual(response.candidates.map(item => item.effect.code), [rush, rush, stone]);
		await reconnect(1);
		await reply(1, [2]);
		await passRush(1);
		for (const kind of ['card_selection', 'field_location', 'monster_position']) {
			question(1, kind);
			await reply(1, [0]);
		}
		await passRush(0); // 链后快速窗口
		await passRush(0); // 重开的结束阶段窗口
	}

	async function oneForOne(fromDeck) {
		await act(0, 'activate');
		const spell = placement(0, 'spell_trap');
		assert.equal(spell.card.zone, 'hand');
		assert.equal(spell.card.player, 'first');
		assert.equal(zone(updates[0].view, 'first', 'hand').cards[spell.card.index].code, one);
		assert.equal(zone(updates[1].view, 'first', 'hand').count, 5);
		checkSpells([]);
		await reconnect(0);
		await reply(0, [4]);
		checkSpells([[4, one]]);
		assert.equal((await seats[0].request('reply', { decision: spell.id, indices: [0] })).accepted, false);
		assert.deepEqual(question(0, 'card_selection').candidates, [0, 3].map(index => ({ zone: 'hand', player: 'first', index })));
		await reply(0, [0]);
		const mixed = question(0, 'card_selection');
		assert.deepEqual(mixed.candidates, [{ zone: 'hand', player: 'first', index: 2 }, { zone: 'deck', code: stone }]);
		assert.equal(zone(updates[0].view, 'first', 'hand').cards[2].code, stone);
		await reconnect(0);
		const selected = fromDeck ? 1 : 0;
		await reply(0, [selected]);
		const location = placement(0, 'monster');
		assert.deepEqual(location.card, mixed.candidates[selected]);
		await reply(0, [2]);
		const position = question(0, 'monster_position');
		assert.deepEqual(position.card, location.card);
		assert.deepEqual(position.candidates, ['face_up_attack', 'face_up_defense']);
		await reconnect(0);
		await reply(0, [1]);
		checkMonster('first', 2, stone, 'face_up_defense');
		for (const { view } of updates) {
			assert.equal(zone(view, 'first', 'hand').count, fromDeck ? 3 : 2);
			assert.equal(zone(view, 'first', 'deck').count, fromDeck ? 0 : 1);
		}
	}

	await advance();
	await act(0);
	await act(0);
	if (scenario === 'special') {
		await specialSummon();
	} else if (scenario === 'direct-set') {
		// 从单席更新直接构造盖放,同轮被拒后换线重试,全程无召唤目录查询
		const { actions } = updates[0];
		assert.deepEqual(actions.normal_summons, Array(5).fill([{ tributes: 0, sources: ['field'] }]));
		const action_id = { session, revision: actions.revision };
		const summon = { kind: 'set_summon', card: { player: 'first', zone: 'hand', index: 4 }, column: 3, tributes: [] };
		assert.equal((await seats[1].request('start', { action_id, action: summon })).accepted, false);
		const invalid = { ...summon, card: { ...summon.card, index: 5 } };
		assert.equal((await seats[0].request('start', { action_id, action: invalid })).reason, 'invalid_target');
		await reconnect(0);
		assert.equal((await seats[0].request('start', { action_id, action: summon })).accepted, true);
		await advance();
		assert.equal((await seats[0].request('start', { action_id, action: summon })).accepted, false);
		assert.equal(updates[0].actions.normal_summon_remaining, false);
		assert.deepEqual(updates[0].actions.normal_summons, []);
		for (const [index, { view }] of updates.entries()) {
			const slot = view.field.find(item => item.player === 'first' && item.zone === 'monster' && item.column === 3);
			assert.equal(slot.card.position, 'face_down_defense');
			assert.equal(slot.card.code, index === 0 ? rat : undefined);
		}
	} else if (scenario === 'sage') {
		await summonSage();
	} else if (scenario === 'chain') {
		await chain();
	} else if (scenario === 'last-column') {
		await lastColumn();
	} else if (scenario === 'moon' || scenario === 'torrent') {
		await summonResponse(scenario === 'moon' ? moon : torrent);
	} else if (scenario === 'summon-set' || scenario === 'summon-chain') {
		await additionalSummon(scenario === 'summon-set');
	} else if (scenario === 'stone') {
		await stoneTiming();
	} else if (scenario === 'end') {
		await endTiming();
	} else if (scenario === 'pass' || scenario === 'battle') {
		await battle(scenario === 'battle');
	} else {
		await oneForOne(scenario === 'deck');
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
	await Promise.all(rooms.map((room, index) => play(port, room, scenarios[index].name)));
	server.stdin.end('stop\n');
	for (const { session, steps } of scenarios) {
		const summary = JSON.parse((await output.next()).value);
		assert.deepEqual(summary, { session, steps, errors: 0 });
	}
	assert.equal((await stopped)[0], 0);
} finally {
	clearTimeout(deadline);
	if (server.exitCode === null) {
		server.kill();
	}
}
