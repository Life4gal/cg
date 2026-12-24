import { Arena } from './arena.mjs';

const params = new URLSearchParams(location.hash.slice(1));
const port = Number(params.get('port'));
const token = params.get('token');
const displayKey = 'shown:' + token;
const arena = new Arena();
const guide = document.querySelector('#guide');
fetch('/guide.json').then(response => response.json()).then(data => {
	if (!data) return;
	guide.querySelector('summary').textContent = '演练 · ' + data.title;
	const list = guide.querySelector('ol');
	for (const text of data.steps) {
		const step = document.createElement('li');
		step.textContent = text;
		list.append(step);
	}
	guide.hidden = false;
}).catch(error => console.warn('无法加载演练说明', error));

const notice = document.querySelector('#notice');
const timing = document.querySelector('#timing');
let socket;
let frame;
let pending;
let changingTiming = false;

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

function lock(locked) {
	arena.lock(locked);
	timing.disabled = locked;
}

function intent(kind, fields = {}) {
	if (!frame || socket.readyState !== WebSocket.OPEN) return;
	lock(true);
	changingTiming = kind === 'timing';
	socket.send(JSON.stringify({ type: 'intent', frame, kind, ...fields }));
	frame = undefined;
}

function present(state) {
	// 切换时点后仍是同一个待答时,保留尚未确认的选卡顺序
	const keepSelection = changingTiming && state.pending && JSON.stringify(state.pending) === JSON.stringify(pending);
	pending = state.pending;
	changingTiming = false;
	frame = state.locked ? undefined : state.frame;
	timing.value = state.timing;
	lock(state.locked);
	status(state.notice);
	if (state.notice && !state.locked) console.warn('本席操作反馈', state.notice);
	if (state.pending_error) console.error('无法显示当前待答', state.pending_error);
	if (!state.view || keepSelection) return;
	document.title = (state.view.viewer === 'first' ? '先手' : '后手') + ' · 星轨双人决斗';
	arena.render(state, intent);
	if (state.display) {
		if (sessionStorage.getItem(displayKey) !== state.display) {
			arena.reveal(state.view.disclosures);
			sessionStorage.setItem(displayKey, state.display);
		}
		socket.send(JSON.stringify({ type: 'shown', display: state.display }));
	}
}

function connect() {
	lock(true);
	status('连接中…');
	socket = new WebSocket('ws://127.0.0.1:' + port + '/seat');
	socket.onopen = () => socket.send(JSON.stringify({ type: 'attach', token }));
	socket.onmessage = event => present(JSON.parse(event.data));
	socket.onclose = () => {
		frame = undefined;
		lock(true);
		status('连接已断开', true);
	};
}

timing.onchange = () => intent('timing', { mode: timing.value });
if (Number.isInteger(port) && port > 0 && port <= 65535 && token) connect();
else status('请使用本机服务输出的席位链接进入对局。');
