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
	const actions = { 3: 'activate', 10: 'normal_summon', 12: 'declare_attack' };
	const action = actions[applied] ?? 'advance_phase';
	const { options } = await client.request('expand', { action }, 'options');
	assert.equal(options.player, player);
	assert.equal(options.id.session, session);
	const index = { activate: 1, normal_summon: 2 }[action] ?? 0;
	assert.ok(index < options.candidates.length);
	assert.equal(options.id.revision, message.actions.revision);
	const start = action === 'normal_summon'
		? { catalog: options.id, summon: options.candidates[index] }
		: { catalog: options.id, index };
	if (applied === 1) {
		const wrong = { ...options.id, session: session === '100' ? '101' : '100' };
		assert.equal((await client.request('start', { catalog: wrong, index })).accepted, false);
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
// 同一流中的查询完成后,终局确认已在房间内生效
const final = await client.request('expand', { action: 'advance_phase' }, 'options');
assert.equal(final.options, null);
client.close();
await client.closed;
assert.equal((await bind()).acknowledged, '13');
assert.equal((await client.receive('sync')).view.outcome.winner, 'second');
client.close();
await client.closed;
