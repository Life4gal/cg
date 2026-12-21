import assert from 'node:assert/strict';
import { connect } from './socket.mjs';

const [port, session, ticket, player] = process.argv.slice(2);
const first = player === 'first';
let client;
let applied = 0;
let displays = 0;
let synchronizing = false;
let previousStart;
let originalDecision;

async function bind() {
	client = await connect(port, session, ticket);
	const bound = await client.receive('bound');
	assert.equal(bound.player, player);
	assert.equal(bound.session, session);
	return bound;
}

async function act(message) {
	if (message.pending) {
		assert.equal(message.pending.player, player);
		assert.equal(message.pending.kind, applied === 4 ? 'field_location' : 'card_selection');
		assert.ok(message.pending.candidates.length > 2);
		const reply = { decision: message.pending.id, indices: [2] };
		const invalid = await client.request('reply', { ...reply, indices: [] });
		assert.equal(invalid.accepted, false);
		assert.equal((await client.request('reply', reply)).accepted, true);
		return;
	}
	if (message.status !== 'idle' || message.view.turn_player !== player) {
		return;
	}

	if (applied === 2) {
		assert.equal((await client.request('start', previousStart)).accepted, false);
	}
	const phases = { 1: 'standby', 2: 'main_1', 6: 'end', 7: 'end_turn', 8: 'standby', 9: 'main_1', 11: 'battle' };
	const action_id = { session, revision: message.actions.revision };
	const actions = {
		3: { kind: 'activate', ...message.actions.activations[1] },
		10: { kind: 'normal_summon', card: { player, zone: 'hand', index: 0 }, column: 2, tributes: [] },
		12: { kind: 'declare_attack', attacker: { player, zone: 'monster', column: 2 }, target: null },
	};
	const start = { action_id, action: actions[applied] ?? { kind: 'advance_phase', destination: phases[applied] } };
	if (applied === 1) {
		const wrong = { ...action_id, session: session === '100' ? '101' : '100' };
		assert.equal((await client.request('start', { ...start, action_id: wrong })).accepted, false);
	}
	assert.equal((await client.request('start', start)).accepted, true);
	previousStart = start;
}

function apply(message) {
	assert.equal(message.session, session);
	assert.equal(message.view.viewer, player);
	const sequence = Number(message.seq);
	if (sequence <= applied) {
		return;
	}
	assert.equal(sequence, applied + 1);
	applied = sequence;
	const { zones, disclosures } = message.view;
	for (const zone of zones) {
		if (zone.zone === 'deck' || (zone.zone === 'hand' && zone.player !== player)) {
			assert.deepEqual(zone.cards, []);
		}
	}
	assert.equal(disclosures.length, applied === 5 ? (first ? 1 : 2) : 0);
	for (const disclosure of disclosures) {
		assert.deepEqual(Object.keys(disclosure), ['cards']);
		assert.ok(disclosure.cards.length > 0);
		assert.ok(disclosure.cards.every(code => code === 70500072));
		displays++;
	}
	if (applied === 5) {
		assert.equal(message.status, 'waiting');
		assert.equal(Boolean(message.pending), first);
		originalDecision = message.pending?.id;
	}
}

await bind();
while (applied < 13 || synchronizing) {
	const message = await client.receive();
	if (message.type === 'sync') {
		assert.ok(synchronizing);
		assert.equal(Number(message.seq), applied);
		assert.deepEqual(message.view.disclosures, []);
		if (first) {
			assert.deepEqual(message.pending.id, originalDecision);
		}
		synchronizing = false;
	} else {
		assert.equal(message.type, 'update');
		apply(message);
		if (applied === 5) {
			// 客户端已应用,故意在确认前换线。新连接必须收到完整的原始更新。
			const previous = client;
			const bound = await bind();
			assert.equal(bound.acknowledged, '4');
			await previous.closed;
			const duplicate = await client.receive('update');
			assert.deepEqual(duplicate, message);
			apply(duplicate);
			synchronizing = true;
		}
		client.send('ack', { seq: message.seq });
	}
	if (!synchronizing) {
		await act(message);
	}
	if (applied === 13) {
		assert.equal(message.status, 'finished');
		assert.deepEqual(message.view.outcome, { winner: 'second', reason: 'life_points' });
		assert.equal(message.view.life_points[0], 0);
	}
}
assert.equal(displays, first ? 1 : 2);
// 终局拒绝过期提交,收到结果时已处理先前的确认。
assert.equal((await client.request('start', previousStart)).accepted, false);
client.close();
await client.closed;
assert.equal((await bind()).acknowledged, '13');
assert.equal((await client.receive('sync')).view.outcome.winner, 'second');
client.close();
await client.closed;
