import { Arena, actions } from './arena.mjs';

const version = 2;
const params = new URLSearchParams(location.hash.slice(1));
const port = Number(params.get('port'));
const session = params.get('session');
const ticket = params.get('ticket');
const placementKey = 'placement:' + ticket;
const arena = new Arena();
const notice = document.querySelector('#notice');
let socket;
let requestId = 0;
let submission;
let catchingUp = false;
const queries = new Set();
const catalogs = [];

function status(message, retry = false) {
	notice.hidden = !message;
	notice.replaceChildren(message);
	if (retry) {
		const button = document.createElement('button');
		button.textContent = '重新连接';
		button.onclick = connect;
		notice.append(button);
	}
}

function send(type, fields) {
	socket.send(JSON.stringify({ version, type, ...fields }));
}

function submit(type, fields) {
	if (submission || catchingUp || socket.readyState !== WebSocket.OPEN) return;
	submission = String(++requestId);
	arena.lock(true);
	send(type, { request_id: submission, ...fields });
}

function start(catalog, index) {
	submit('start', { catalog, index });
}

function offerActions() {
	arena.offer(catalogs, start);
	// 当前席位已处理完阶段待答。仅有一个合法推进动作时，按通常提交路径推进。
	if (arena.view.phase !== 'draw' && arena.view.phase !== 'standby') return;
	if (catalogs.length !== 1) return;
	const [{ id, candidates }] = catalogs;
	if (id.action === 'advance_phase' && candidates.length === 1) start(id, 0);
}

function present(message) {
	document.title = (message.view.viewer === 'first' ? '先手' : '后手') + ' · 星轨双人决斗';
	queries.clear();
	catalogs.length = 0;
	submission = undefined;
	arena.lock(false);
	// 同一标签页刷新时，仍能把表示形式选项放在刚选中的格子旁
	const { pending } = message;
	const placement = JSON.parse(sessionStorage.getItem(placementKey));
	const showPlacement = pending?.kind === 'monster_position' && placement?.seq === message.seq;
	if (!showPlacement) sessionStorage.removeItem(placementKey);
	arena.render(message, indices => {
		if (pending.kind === 'monster_location') {
			const seq = String(BigInt(message.seq) + 1n);
			sessionStorage.setItem(placementKey, JSON.stringify({ seq, column: pending.candidates[indices[0]] }));
		}
		submit('reply', { decision: pending.id, indices });
	}, showPlacement ? placement.column : undefined);
	if (message.type === 'update') send('ack', { seq: message.seq });
	if (message.status === 'idle' && !message.pending && !message.pending_error && message.view.turn_player === message.view.viewer) {
		for (const action of Object.keys(actions)) {
			const request_id = String(++requestId);
			queries.add(request_id);
			send('expand', { request_id, action });
		}
	}
}

function receive(message) {
	if (message.version !== version || (message.session && message.session !== session)) {
		socket.close();
		return;
	}
	switch (message.type) {
		case 'bound':
			catchingUp = message.seq !== '0';
			status(catchingUp ? '正在恢复对局…' : '等待对方入席…');
			break;
		case 'update': {
			// 展示随原更新送达。每个标签页按本席序号去重，补发期间等 sync 再开放操作。
			const key = 'disclosure:' + ticket;
			if (message.view.disclosures.length && BigInt(message.seq) > BigInt(sessionStorage.getItem(key) ?? 0)) {
				arena.reveal(message.view.disclosures);
				sessionStorage.setItem(key, message.seq);
			}
			if (catchingUp) {
				send('ack', { seq: message.seq });
				break;
			}
			status('');
			present(message);
			break;
		}
		case 'sync':
			catchingUp = false;
			status('');
			present(message);
			break;
		case 'options': {
			if (!queries.delete(message.request_id)) break;
			if (message.options?.candidates.length) catalogs.push(message.options);
			if (!queries.size) offerActions();
			break;
		}
		case 'result':
			if (!message.accepted && queries.delete(message.request_id)) {
				queries.clear();
				socket.onclose = null;
				socket.close();
				status('候选查询失败 · ' + message.reason, true);
			} else if (!message.accepted && message.request_id === submission) {
				submission = undefined;
				arena.lock(false);
				status('操作被拒绝 · ' + message.reason);
			}
			break;
		case 'error':
			status('连接错误 · ' + message.reason);
			break;
		case 'closed':
			arena.lock(true);
			status('房间已关闭');
			socket.onclose = null;
			break;
	}
}

function connect() {
	status('连接中…');
	socket = new WebSocket('ws://127.0.0.1:' + port + '/duel');
	socket.onopen = () => send('bind', { session, ticket });
	socket.onmessage = event => receive(JSON.parse(event.data));
	socket.onclose = () => {
		arena.lock(true);
		status('连接已断开', true);
	};
}

if (Number.isInteger(port) && port > 0 && port <= 65535 && ticket && session) connect();
else status('请使用本机服务输出的席位链接进入对局。');
