import assert from 'node:assert/strict';
import { on, once } from 'node:events';

// 每次绑定都建立真实连接,仅使用本席凭据和v2消息
export async function connect(port, session, ticket) {
	const socket = new WebSocket('ws://127.0.0.1:' + port + '/duel');
	const messages = on(socket, 'message', { close: ['close'] });
	const closed = once(socket, 'close');
	await once(socket, 'open');

	function send(type, fields) {
		socket.send(JSON.stringify({ version: 2, type, ...fields }));
	}

	async function receive(type) {
		const { value, done } = await messages.next();
		assert.equal(done, false, 'connection closed before ' + type);
		const message = JSON.parse(value[0].data);
		assert.equal(message.version, 2);
		if (type) {
			assert.equal(message.type, type, JSON.stringify(message));
		}
		return message;
	}

	let nextId = 1;
	async function request(type, fields, expected = 'result') {
		const request_id = String(nextId++);
		send(type, { request_id, ...fields });
		const result = await receive(expected);
		assert.equal(result.request_id, request_id);
		return result;
	}

	send('bind', { session, ticket });
	return { send, receive, request, closed, close: () => socket.close() };
}
