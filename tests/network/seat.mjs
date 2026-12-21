import assert from 'node:assert/strict';
import { once, on } from 'node:events';

// 浏览器一侧只掌握页面来源、宿主端口和本机凭据。
export async function attach({ origin, port, token }) {
	const socket = new WebSocket('ws://127.0.0.1:' + port + '/seat', { headers: { Origin: origin } });
	const messages = on(socket, 'message', { close: ['close'] });
	const closed = once(socket, 'close');
	await Promise.race([
		once(socket, 'open'),
		once(socket, 'error').then(() => { throw new Error('handshake failed'); }),
	]);
	const send = message => socket.send(JSON.stringify(message));
	send({ type: 'attach', token });

	async function receive(until = state => !state.locked) {
		for (;;) {
			const { value, done } = await messages.next();
			assert.equal(done, false, 'page disconnected');
			const state = JSON.parse(value[0].data);
			assert.equal(state.type, 'state');
			assert.equal(typeof state.frame, 'string');
			assert.equal(state.actions, undefined);
			assert.equal(state.pending?.id, undefined);
			if (until(state)) return state;
		}
	}

	function intent({ frame }, kind, fields = {}) {
		send({ type: 'intent', frame, kind, ...fields });
	}
	return { receive, intent, send, closed, close: () => socket.close() };
}
