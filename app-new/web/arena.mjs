const phases = { draw: '抽卡阶段', standby: '准备阶段', main_1: '主要阶段 1', battle: '战斗阶段', main_2: '主要阶段 2', end: '结束阶段' };
export const actions = {
	normal_summon: '通常召唤', set_summon: '盖放怪兽', flip_summon: '反转召唤', change_position: '变更表示',
	activate: '发动', set_spell_trap: '盖放魔陷', declare_attack: '攻击宣言', advance_phase: '推进阶段',
};
const zones = { hand: '手牌', deck: '主卡组', extra_deck: '额外卡组', graveyard: '墓地', banished: '除外',
	monster: '怪兽', extra_monster: '额外怪兽', spell_trap: '魔陷', field_spell: '场地' };
const positions = { face_up_attack: '表侧攻击', face_up_defense: '表侧守备', face_down_defense: '里侧守备' };
const questions = { trigger_order: '选择发动顺序', card_selection: '选择卡片', monster_location: '选择怪兽区',
	monster_position: '选择表示形式', chain_response: '连锁响应', attack_replay: '攻击卷回' };
const events = { normal_summon_success: '召唤成功', battle_destroyed: '战斗破坏', card_drawn: '抽卡',
	sent_to_graveyard: '送去墓地', phase_end: '结束阶段', special_summon_success: '特殊召唤成功', flip: '反转' };
const field = document.querySelector('#field');
const preview = document.querySelector('#preview');
const controls = document.querySelector('#controls');
const gallery = document.querySelector('#gallery');
const texts = new Map();

function element(tag, className, text = '') {
	const node = document.createElement(tag);
	node.className = className;
	node.textContent = text;
	return node;
}

function button(text, click, style = '') {
	const node = element('button', style, text);
	node.onclick = click;
	return node;
}

function cardText(code) {
	if (!texts.has(code)) {
		texts.set(code, fetch('/cards/' + code + '.json').then(response => response.json()).catch(() => ({})));
	}
	return texts.get(code);
}

function face(code) {
	const node = element('span', code ? 'card' : 'card back');
	if (code) {
		const image = new Image();
		image.alt = String(code);
		image.src = '/cards/' + code + '.jpg';
		node.append(image);
	}
	return node;
}

function inspect(code) {
	const title = element('h2', '', String(code));
	const description = element('p', '');
	preview.replaceChildren(face(code), title, description);
	preview.hidden = false;
	cardText(code).then(data => {
		title.textContent = data.name ?? String(code);
		description.textContent = data.desc ?? '';
	});
}

function identify(node, code) {
	if (!code) return;
	node.onmouseenter = node.onfocus = () => inspect(code);
	cardText(code).then(data => node.title = data.name ?? String(code));
}

function showCards(title, cards) {
	const list = gallery.querySelector('div');
	if (!gallery.open || gallery.querySelector('h2').textContent !== title) list.replaceChildren();
	gallery.querySelector('h2').textContent = title;
	for (const { code } of cards) {
		const card = face(code);
		identify(card, code);
		list.append(card);
	}
	if (!gallery.open) gallery.showModal();
}

function zone(view, player, name) {
	return view.zones.find(item => item.player === player && item.zone === name);
}

function findSlot(view, location) {
	return view?.field.find(slot => slot.zone === location.zone && slot.player === location.player && slot.column === location.column);
}

// 以当前视图的位置匹配操作。相同落点存在多套祭品时，仍须在列表中明确选择。
const targets = new Map();

function locationKey({ player, zone, column, index }) {
	return [player, zone, column, index].join('/');
}

function clearTargets() {
	for (const node of targets.values()) {
		node.classList.remove('available');
		node.onclick = null;
	}
}

function highlight(locations, choose) {
	clearTargets();
	const keys = locations.map(locationKey);
	keys.forEach((key, index) => {
		const node = targets.get(key);
		if (!node || keys.indexOf(key) !== keys.lastIndexOf(key)) return;
		node.classList.add('available');
		node.onclick = () => {
			if (!controls.inert) choose(index);
		};
	});
}

function codeAt(view, location) {
	if (!location) return;
	if (location.code) return location.code;
	if (location.index !== undefined) return zone(view, location.player, location.zone).cards[location.index]?.code;
	return findSlot(view, location)?.card?.code;
}

function describe(view, location) {
	const side = location.player && location.player !== view.viewer ? '对方' : '';
	const index = location.column ?? location.index;
	return side + zones[location.zone] + (index === undefined ? '' : ' ' + (index + 1));
}

function slotNode(slot, previous) {
	const { card, zone, column } = slot;
	const node = element('div', 'slot ' + zone);
	targets.set(locationKey(slot), node);
	node.setAttribute('aria-label', zones[zone] + (column === undefined ? '' : ' ' + (column + 1)));
	if (card) {
		const down = card.position === 'face_down_defense';
		const image = face(down ? undefined : card.code);
		if (zone.includes('monster') && card.position?.endsWith('defense')) image.classList.add('defense');
		if (previous && !findSlot(previous, slot)?.card) node.classList.add('arrival');
		identify(image, card.code);
		node.append(image);
	}
	return node;
}

function pile(view, player, name) {
	const { count, cards } = zone(view, player, name);
	const node = element('div', 'slot pile ' + name);
	if (count) node.append(face(cards.at(-1)?.code));
	node.append(element('span', 'count', zones[name] + ' ' + count));
	if (cards.length) {
		node.onclick = () => showCards(zones[name], cards);
		identify(node, cards.at(-1).code);
	}
	return node;
}

function half(view, player, previous) {
	const rival = player !== view.viewer;
	const area = element('div', rival ? 'half rival' : 'half');
	const row = name => view.field.filter(slot => slot.player === player && slot.zone === name).map(slot => slotNode(slot, previous));
	area.append(...row('field_spell'), ...row('monster'), pile(view, player, 'graveyard'),
		pile(view, player, 'extra_deck'), ...row('spell_trap'), pile(view, player, 'deck'), pile(view, player, 'banished'));
	const hand = element('div', 'hand');
	const { count, cards } = zone(view, player, 'hand');
	hand.style.setProperty('--count', count);
	if (previous && zone(previous, player, 'hand').count < count) hand.classList.add('gain');
	for (let i = 0; i < count; i++) {
		const code = cards[i]?.code;
		const card = face(code);
		if (!rival) targets.set(locationKey({ player, zone: 'hand', index: i }), card);
		card.style.setProperty('--tilt', (i - (count - 1) / 2) * 3 + 'deg');
		identify(card, code);
		hand.append(card);
	}
	area.append(hand);
	const seat = document.querySelector(rival ? '#opponent' : '#self');
	const index = player === 'first' ? 0 : 1;
	const lp = view.life_points[index];
	seat.replaceChildren(element('span', 'emblem', rival ? '☾' : '☼'), element('span', '', (rival ? '对方' : '我方') + (index ? ' · 后手' : ' · 先手')),
		element('strong', '', 'LP ' + lp), element('div', 'bar'));
	seat.style.setProperty('--life', Math.min(100, lp / 80) + '%');
	const difference = lp - previous?.life_points[index];
	if (difference) seat.append(element('b', 'damage', difference > 0 ? '+' + difference : difference));
	return area;
}

function drawField(view, previous) {
	targets.clear();
	const opponent = view.viewer === 'first' ? 'second' : 'first';
	const center = element('div', 'center');
	const phase = element('div', 'phase');
	phase.append(element('small', '', 'TURN ' + view.turn_id), element('strong', '', phases[view.phase]));
	if (previous?.phase !== view.phase) phase.classList.add('change');
	center.append(phase);
	for (const slot of view.field.filter(slot => slot.zone === 'extra_monster')) {
		const node = slotNode(slot, previous);
		node.style.gridColumn = (view.viewer === 'first' ? slot.column : 4 - slot.column) + 2;
		if (slot.card?.controller === opponent) node.classList.add('rival');
		center.append(node);
	}
	field.replaceChildren(half(view, opponent, previous), center, half(view, view.viewer, previous));
	if (!previous) {
		const code = zone(view, view.viewer, 'hand').cards[0]?.code;
		if (code) inspect(code);
	}
}

function choiceButton(view, item, click) {
	if (typeof item === 'number') return button('第 ' + (item + 1) + ' 列', click);
	if (typeof item === 'string') return button(positions[item], click);
	if (item.kind === 'cancel') return button('取消攻击', click);
	if (item.kind === 'direct') return button('直接攻击', click);
	const source = item.card ?? item.source ?? item.attacker ?? item.target ?? item;
	const code = item.effect?.code ?? codeAt(view, source);
	const parts = [describe(view, source)];
	if (item.tributes) {
		for (const tribute of item.tributes) parts.push('解放 ' + describe(view, tribute));
		parts.push('→ 第 ' + (item.column + 1) + ' 列');
	}
	if (item.placement) parts.push('→ ' + describe(view, item.placement));
	if (item.attacker) parts.push(item.target ? '→ ' + describe(view, item.target) : '直接攻击');
	if (item.position) parts.push(positions[item.position]);
	if (item.effect) parts.push('效果 ' + (item.effect.index + 1));
	if (item.event) {
		parts.push(events[item.event] ?? item.event);
		if (item.chain_link) parts.push('连锁 ' + item.chain_link);
		if (item.player) parts.push(item.player === view.viewer ? '我方' : '对方');
		if (item.amount !== undefined) parts.push(String(item.amount));
	}
	const node = button('', click, 'choice');
	const label = element('span', '', parts.join(' · '));
	node.append(face(code), label);
	if (code) {
		identify(node, code);
		cardText(code).then(data => label.prepend(element('strong', '', data.name ?? String(code))));
	}
	return node;
}

function prompt(view, question, reply) {
	const { kind, candidates, optional } = question;
	const title = element('h2', '', questions[kind]);
	const list = element('div', 'choices');
	controls.replaceChildren(title, list);
	if (question.card) {
		const code = codeAt(view, question.card);
		if (code) inspect(code);
	}
	if (kind !== 'card_selection' && kind !== 'trigger_order') {
		candidates.forEach((item, index) => list.append(choiceButton(view, item, () => reply([index]))));
		if (kind === 'monster_location') {
			highlight(candidates.map(column => ({ player: view.viewer, zone: 'monster', column })), index => reply([index]));
		}
		if (kind === 'chain_response') controls.append(button('放过', () => reply([])));
		return;
	}
	const min = question.min ?? (optional ? 0 : candidates.length);
	const max = Math.min(question.max ?? candidates.length, candidates.length);
	const selected = [];
	const confirm = button('', () => reply(selected), 'primary');
	controls.append(confirm);
	function refresh() {
		confirm.disabled = selected.length < min;
		confirm.textContent = !selected.length && !min ? '放过' : '确认 ' + selected.length + ' / ' + max;
		Array.from(list.children).forEach((node, index) => {
			const order = selected.indexOf(index);
			node.disabled = order < 0 && selected.length >= max;
			if (order < 0) delete node.dataset.order;
			else node.dataset.order = order + 1;
		});
	}
	title.append(element('small', '', '选择 ' + (min === max ? min : min + ' – ' + max) + ' 项'));
	candidates.forEach((item, index) => list.append(choiceButton(view, item, () => {
		const order = selected.indexOf(index);
		if (order < 0) selected.push(index);
		else selected.splice(order, 1);
		refresh();
	})));
	if (kind === 'card_selection') highlight(candidates, index => list.children[index].click());
	refresh();
}

export class Arena {
	lock(locked) {
		controls.inert = locked;
	}

	reveal(disclosures) {
		showCards('展示卡片', disclosures.flatMap(group => group.cards.map(code => ({ code }))));
	}

	render(message, reply) {
		const { view, pending, pending_error } = message;
		drawField(view, this.view);
		this.view = view;
		this.menu = element('div', 'menu');
		if (view.outcome) {
			const { winner, reason } = view.outcome;
			const result = !winner ? '平局' : winner === view.viewer ? '胜利' : '败北';
			const reasons = { life_points: '基本分归零', deck_out: '抽卡不足', effect: '效果胜利', surrender: '投降' };
			controls.replaceChildren(element('h2', 'result', result), element('span', '', reasons[reason]));
		} else if (pending_error) {
			controls.textContent = '当前问题无法显示 · ' + pending_error;
		} else if (pending) {
			prompt(view, pending, reply);
		} else if (message.status === 'waiting' || view.turn_player !== view.viewer) {
			controls.textContent = '等待对方操作';
		} else {
			this.showMenu();
		}
	}

	showMenu() {
		clearTargets();
		controls.replaceChildren(element('h2', '', '我方行动'), this.menu);
	}

	offer(action, candidates, start) {
		if (action === 'advance_phase') {
			this.menu.append(button(actions[action], () => start(0), 'primary'));
			return;
		}
		// 先选来源，再按服务端返回的原始下标提交落点、对象或效果。
		const sources = new Map();
		candidates.forEach((item, index) => {
			const source = item.card ?? item.attacker;
			const key = locationKey(source);
			if (!sources.has(key)) sources.set(key, { source, indices: [] });
			sources.get(key).indices.push(index);
		});
		const groups = Array.from(sources.values());
		const select = ({ source, indices }) => {
			if (indices.length === 1 && groups.length > 1) return start(indices[0]);
			const list = element('div', 'choices');
			const locations = indices.map(index => {
				const item = candidates[index];
				list.append(choiceButton(this.view, item, () => start(index)));
				if (item.column !== undefined) return { player: source.player, zone: 'monster', column: item.column };
				if (item.placement) return { player: source.player, ...item.placement };
				return item.target ?? source;
			});
			highlight(locations, index => start(indices[index]));
			controls.replaceChildren(element('h2', '', actions[action]), list, button('返回', groups.length > 1 ? choose : () => this.showMenu()));
		};
		const choose = () => {
			if (groups.length === 1) return select(groups[0]);
			const list = element('div', 'choices');
			for (const group of groups) {
				const choice = group.indices.length === 1 ? candidates[group.indices[0]] : group.source;
				list.append(choiceButton(this.view, choice, () => select(group)));
			}
			highlight(groups.map(group => group.source), index => select(groups[index]));
			controls.replaceChildren(element('h2', '', actions[action]), list, button('返回', () => this.showMenu()));
		};
		this.menu.append(button(actions[action], choose));
	}
}
