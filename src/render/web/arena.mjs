const phases = { draw: '抽卡阶段', standby: '准备阶段', main_1: '主要阶段 1', battle: '战斗阶段', main_2: '主要阶段 2', end: '结束阶段' };
const actions = {
	normal_summon: '通常召唤', special_summon: '特殊召唤', set_summon: '盖放怪兽', flip_summon: '反转召唤', change_position: '变更表示',
	activate: '发动', set_spell_trap: '盖放魔陷', declare_attack: '攻击宣言', advance_phase: '推进阶段',
};
const zones = { hand: '手牌', deck: '主卡组', extra_deck: '额外卡组', graveyard: '墓地', banished: '除外',
	monster: '怪兽', extra_monster: '额外怪兽', spell_trap: '魔陷', field_spell: '场地' };
const positions = { face_up_attack: '表侧攻击', face_up_defense: '表侧守备', face_down_defense: '里侧守备' };
const questions = { trigger_order: '选择发动顺序', card_selection: '选择卡片', overlay_selection: '取除一张超量素材',
	monster_position: '选择表示形式', chain_response: '连锁响应', attack_replay: '攻击卷回' };
const events = { normal_summon_success: '召唤成功', battle_destroyed: '战斗破坏', card_drawn: '抽卡',
	sent_to_graveyard: '送去墓地', phase_end: '结束阶段', special_summon_success: '特殊召唤成功', flip: '反转' };
const field = document.querySelector('#field');
const preview = document.querySelector('#preview');
const controls = document.querySelector('#controls');
const gallery = document.querySelector('#gallery');
const galleryActions = document.querySelector('#gallery-actions');
const overlayConfirm = document.querySelector('#overlay-confirm');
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
		cardText(code).then(data => {
			const name = data.name ?? String(code);
			const label = () => element('span', 'missing-picture', name);
			if (data.fixture) {
				node.prepend(label());
				return;
			}
			const image = new Image();
			image.alt = name;
			image.onerror = () => image.replaceWith(label());
			image.src = '/cards/' + code + '.jpg';
			node.prepend(image);
		});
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
	node.dataset.code = code;
	cardText(code).then(data => node.title = data.name ?? String(code));
}

document.addEventListener('click', event => {
	if (preview.contains(event.target) || event.target.closest('#guide')) return;
	const card = event.target.closest('[data-code]');
	if (card) inspect(Number(card.dataset.code));
	else preview.hidden = true;
}, true);

gallery.addEventListener('close', () => {
	if (gallery.contains(preview)) {
		preview.hidden = true;
		controls.before(preview);
	}
});

function showCards(title, cards, hint = '') {
	galleryActions.textContent = hint;
	for (const card of cards) card.classList.remove('inspected');
	preview.hidden = true;
	gallery.append(preview);
	const list = gallery.querySelector('div');
	if (!gallery.open || gallery.querySelector('h2').textContent !== title) list.replaceChildren();
	gallery.querySelector('h2').textContent = title;
	list.append(...cards);
	if (!gallery.open) gallery.showModal();
}

function zone(view, player, name) {
	return view.zones.find(item => item.player === player && item.zone === name);
}

function findSlot(view, location) {
	return view?.field.find(slot => slot.zone === location.zone && slot.player === location.player && slot.column === location.column);
}

// 以当前视图的位置匹配操作。
const targets = new Map();
const actionClasses = Object.keys(actions).map(action => 'action-' + action);

function locationKey({ player, zone, column, index }) {
	return [player, zone, column, index].join('/');
}

function clearTargets() {
	for (const node of targets.values()) {
		node.pile?.classList.remove('available', 'action-available', ...actionClasses);
		node.classList.remove('available', 'action-available', 'attack-target', 'attacking', ...actionClasses);
		node.onclick = null;
	}
}

function highlight(locations, choose, style = 'available') {
	clearTargets();
	const keys = locations.map(location => location && locationKey(location));
	keys.forEach((key, index) => {
		const node = targets.get(key);
		if (!node || keys.indexOf(key) !== keys.lastIndexOf(key)) return;
		node.pile?.classList.add('available', style);
		node.classList.add('available', style);
		node.onclick = () => {
			if (controls.inert) return;
			if (gallery.open) gallery.close();
			choose(index);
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

// 名称只取自本席当前可见的卡片,同名实例仍按原格位撤回
function cardName(view, location) {
	const code = codeAt(view, location);
	const label = element('span', 'card-name', describe(view, location));
	if (code) cardText(code).then(data => label.textContent = data.name ?? String(code));
	return label;
}

function undoCard(view, location, click) {
	const node = button('撤回 · ', click);
	node.append(cardName(view, location));
	node.title = describe(view, location);
	return node;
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
		identify(node, card.code);
		node.append(image);
		if (slot.overlays?.length) {
			const inspectMaterials = event => {
				event.stopPropagation();
				showCards('超量素材', slot.overlays.map(({ code, owner }) => {
					const material = face(code);
					identify(material, code);
					material.append(element('span', 'count', owner === 'first' ? '持有者 · 先手' : '持有者 · 后手'));
					return material;
				}));
			};
			node.append(button('素材 ' + slot.overlays.length, inspectMaterials, 'count overlays'));
		}
	}
	return node;
}

function pile(view, player, name) {
	const { count, cards } = zone(view, player, name);
	const node = element('div', 'slot pile ' + name);
	if (count) node.append(face(name === 'extra_deck' ? undefined : cards.at(-1)?.code));
	node.append(element('span', 'count', zones[name] + ' ' + count));
	if (cards.length) {
		const faces = cards.map(({ code }, index) => {
			const card = face(code);
			identify(card, code);
			card.pile = node;
			targets.set(locationKey({ player, zone: name, index }), card);
			return card;
		});
		node.classList.add('inspectable');
		node.onclick = () => showCards(zones[name], faces, name === 'extra_deck' ? '点选卡片查看详情和可用操作' : '');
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
	const phase = element('button', 'phase');
	phase.disabled = true;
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
	return phase;
}

function choiceButton(view, item, click) {
	if (item.kind === 'cancel') return button('取消攻击', click);
	if (item.kind === 'direct') return button('直接攻击', click);
	const source = item.card ?? item.source ?? item.attacker ?? item.target ?? item;
	const code = item.effect?.code ?? codeAt(view, source);
	const parts = [];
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
	const label = element('span', 'label');
	label.append(element('span', 'source from-' + source.zone, describe(view, source)));
	if (parts.length) label.append(parts.join(' · '));
	node.append(face(code), label);
	if (code) {
		identify(node, code);
		cardText(code).then(data => label.prepend(element('strong', '', data.name ?? String(code))));
	}
	return node;
}

function monsterZone(view, column) {
	return { player: view.viewer, zone: 'monster', column };
}

function choosePosition(view, question, reply) {
	const slot = question.location && targets.get(locationKey(question.location));
	const code = codeAt(view, question.card);
	const card = face(code);
	identify(card, code);
	const menu = element('div', 'positions');
	for (const [index, position] of question.candidates.entries()) {
		menu.append(button(positions[position], () => reply([index]), position));
	}
	if (slot && !slot.hasChildNodes()) {
		const source = targets.get(locationKey(question.card));
		if (source?.closest('.hand')) source.classList.add('picked');
		card.classList.add('placing');
		slot.append(card, menu);
	} else {
		// 先选表示再选落点的手续在操作区显示选项。
		controls.replaceChildren(element('h2', '', questions.monster_position), card, menu);
	}
}

function chooseResponse(view, candidates, list, reply) {
	let selected;
	const confirm = button('确认发动', () => reply([selected]), 'primary');
	confirm.disabled = true;
	function select(index) {
		selected = selected === index ? undefined : index;
		for (const [i, choice] of Array.from(list.children).entries()) {
			choice.setAttribute('aria-pressed', String(i === selected));
		}
		confirm.disabled = selected === undefined;
	}
	candidates.forEach((item, index) => list.append(choiceButton(view, item, () => select(index))));
	highlight(candidates.map(item => item.source), select, 'action-activate');
	controls.append(confirm, button('放过', () => reply([])));
}

function prompt(view, question, reply, intent) {
	const { kind, candidates, optional } = question;
	if (kind === 'xyz_procedure') {
		controls.className = 'summon-draft';
		controls.append(element('h2', '', '选择超量召唤手续'), cardName(view, question.card));
		targets.get(locationKey(question.card))?.classList.add('summoning');
		let selected;
		const confirm = button('确认手续', () => reply([selected]), 'primary');
		confirm.disabled = true;
		const routes = candidates.map(({ overlay, count }, index) => {
			const label = overlay ? '叠放超量 · 选 1 只' : '常规超量 · 选 ' + count + ' 只';
			return button(label, () => {
				selected = index;
				for (const [i, route] of routes.entries()) route.setAttribute('aria-pressed', String(i === index));
				confirm.disabled = false;
				confirm.textContent = overlay ? '确认叠放超量' : '确认常规超量';
			});
		});
		controls.append(...routes, element('small', '', '确认手续后不能改选其他手续'), confirm);
		return;
	}
	if (kind === 'synchro_material' || kind === 'link_material' || kind === 'xyz_material') {
		const { required, selected, available, complete } = question;
		const toggle = index => intent('toggle_material', { index });
		controls.className = 'summon-draft';
		const title = kind === 'xyz_material'
			? (question.overlay ? '选择叠放素材' : '选择超量素材') + ' · ' + selected.length + ' / ' + question.count
			: kind === 'link_material' ? '选择连接素材' : '选择同调素材';
		controls.append(element('h2', '', title));
		targets.get(locationKey(question.card))?.classList.add('summoning');
		highlight(available.map(index => candidates[index]), index => toggle(available[index]));
		for (const index of selected) {
			const card = candidates[index];
			const slot = targets.get(locationKey(card));
			slot.classList.add('released');
			if (index === required) {
				const requiredLabel = element('span', '', '必选 · ');
				requiredLabel.append(cardName(view, card));
				controls.append(requiredLabel);
			} else {
				slot.classList.add('available');
				slot.onclick = () => toggle(index);
				controls.append(undoCard(view, card, () => toggle(index)));
			}
		}
		const confirm = button('确认素材', () => intent('confirm'), 'primary');
		confirm.disabled = !complete;
		controls.append(confirm);
		return;
	}
	if (kind === 'field_location') {
		const code = codeAt(view, question.card);
		const card = face(code);
		identify(card, code);
		controls.className = 'placement';
		controls.append(element('h2', '', '选择落点'), card, cardName(view, question.card));
		targets.get(locationKey(question.card))?.classList.add('summoning');
		highlight(candidates, index => reply([index]));
		return;
	}
	if (kind === 'monster_position') {
		choosePosition(view, question, reply);
		return;
	}
	const title = element('h2', '', questions[kind]);
	const list = element('div', 'choices');
	controls.replaceChildren(title, list);
	if (kind === 'overlay_selection') {
		const { host } = question;
		targets.get(locationKey(host))?.classList.add('summoning');
		const materials = findSlot(view, host).overlays;
		title.append(element('small', '', '选择后立即支付代价'));
		materials.forEach(({ code, owner }, index) => {
			const item = button('', () => reply([index]), 'choice');
			const label = element('span', 'label');
			const name = element('strong', '', String(code));
			cardText(code).then(data => name.textContent = data.name ?? String(code));
			label.append(name, '素材 ' + (index + 1) + ' · 持有者 ' + (owner === 'first' ? '先手' : '后手'));
			item.append(face(code), label);
			identify(item, code);
			list.append(item);
		});
		return;
	}
	if (kind === 'attack_replay') {
		candidates.forEach((item, index) => list.append(choiceButton(view, item, () => reply([index]))));
		return;
	}
	if (kind === 'chain_response') {
		chooseResponse(view, candidates, list, reply);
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
	const toggle = index => list.children[index].click();
	if (kind === 'card_selection') highlight(candidates, toggle);
	else highlight(candidates.map(item => item.source), toggle, 'action-activate');
	refresh();
}

function destination(item) {
	if (item.placement?.column !== undefined) return { player: item.card.player, ...item.placement };
	return item.target;
}

function showAttack({ attacker, target }) {
	const from = targets.get(locationKey(attacker)).getBoundingClientRect();
	const opponent = target ? targets.get(locationKey(target)) : document.querySelector('#opponent');
	const to = opponent.getBoundingClientRect();
	const x = from.left + from.width / 2;
	const y = from.top + from.height / 2;
	const dx = to.left + to.width / 2 - x;
	const dy = to.top + to.height / 2 - y;
	const arrow = element('div', 'attack-arrow');
	arrow.style.left = x + 'px';
	arrow.style.top = y + 'px';
	arrow.style.width = Math.hypot(dx, dy) + 'px';
	arrow.style.transform = 'rotate(' + Math.atan2(dy, dx) + 'rad)';
	document.body.append(arrow);
	setTimeout(() => arrow.remove(), 850);
}

function confirmOverlay(view, host, card, overlay, standard) {
	const title = overlayConfirm.querySelector('h2');
	title.replaceChildren('在「', cardName(view, host), '」上叠放召唤「', cardName(view, card), '」？');
	const choose = action => () => {
		overlayConfirm.close();
		action();
	};
	const menu = overlayConfirm.querySelector('div');
	menu.replaceChildren(button('确认叠放', choose(overlay), 'primary'));
	if (standard) menu.append(button('作为普通素材', choose(standard)));
	menu.append(button('返回选材', () => overlayConfirm.close()));
	overlayConfirm.showModal();
}

// 两条路线的首张素材按完整格位合并。选择之后改用操作库重新计算的候选。
function chooseXyzMaterial(view, draft, standard, overlay, intent) {
	const choices = new Map();
	const add = (route, kind) => {
		const materials = draft.routes.length === 1 ? draft.candidates : draft.routes[route].candidates;
		for (const [index, location] of materials.entries()) {
			const key = locationKey(location);
			if (!choices.has(key)) choices.set(key, { location });
			choices.get(key)[kind] = draft.routes.length === 1
				? () => intent('toggle_input', { index, selected: false })
				: () => intent('select_route', { index: route, material: index });
		}
	};
	if (standard >= 0) add(standard, 'standard');
	add(overlay, 'overlay');
	const cards = [...choices.values()];
	highlight(cards.map(item => item.location), index => {
		const choice = cards[index];
		if (choice.overlay) confirmOverlay(view, choice.location, draft.card, choice.overlay, choice.standard);
		else choice.standard();
	});
	for (const { location, overlay, standard } of cards) {
		if (!overlay) continue;
		const slot = targets.get(locationKey(location));
		slot.classList.add('overlay-candidate');
		slot.append(element('span', 'overlay-label', standard ? '叠放 / 普通' : '可叠放'));
	}
	if (standard >= 0) controls.append(element('span', 'standard-hint', '普通素材 · 选 ' + draft.routes[standard].count + ' 只'));
	controls.append(element('span', 'overlay-hint', '叠放 · 选 1 只'));
}

export class Arena {
	constructor() {
		// 没有进入本席候选时不会提交请求，不能把它当作权威端拒绝。
		gallery.addEventListener('click', event => {
			const card = event.target.closest('[data-code]');
			if (!card?.pile) return;
			gallery.querySelector('.inspected')?.classList.remove('inspected');
			card.classList.add('inspected');
			if (card.onclick) return;
			galleryActions.textContent = card.pile.classList.contains('extra_deck') ? this.extraDeckHint : '';
		}, true);
		document.addEventListener('click', event => {
			if (controls.contains(event.target) || event.target.closest('#timing, #gallery, #preview, #guide, #overlay-confirm, .overlays')) return;
			if (controls.matches('.summon-draft') && !event.target.closest('.available')) {
				this.intent('cancel');
				return;
			}
			if (controls.matches('.action-choices') && event.target.closest('.available')) return;
			if (controls.matches('.card-menu, .phase-menu, .action-choices')) this.showMenu();
		}, true);
	}

	lock(locked) {
		controls.inert = field.inert = galleryActions.inert = locked;
		if (locked && overlayConfirm.open) overlayConfirm.close();
	}

	reveal(disclosures) {
		const cards = disclosures.flatMap(group => group.cards.map(code => {
			const card = face(code);
			identify(card, code);
			return card;
		}));
		showCards('展示卡片', cards);
	}

	render(message, intent) {
		this.intent = intent;
		if (overlayConfirm.open) overlayConfirm.close();
		const { view, pending, pending_error, draft, options, summonable = [], special_summonable = [] } = message;
		if (gallery.open && gallery.querySelector('h2').textContent !== '展示卡片') gallery.close();
		this.phaseNode = drawField(view, this.view);
		this.view = view;
		if (pending || draft) this.extraDeckHint = '这张卡不在当前可选范围内，请先完成当前选择。';
		else if (view.outcome) this.extraDeckHint = '对局已结束，只能查看卡片。';
		else if (message.status === 'waiting' || view.turn_player !== view.viewer) this.extraDeckHint = '正在等待对方操作，当前只能查看卡片。';
		else if (!['main_1', 'main_2'].includes(view.phase)) this.extraDeckHint = '当前为' + phases[view.phase] + '，无法主动特殊召唤这张卡。';
		else this.extraDeckHint = '当前无法特殊召唤这张卡。请检查召唤条件、场上素材和可用区域。';
		this.sources = new Map();
		preview.hidden = true;
		controls.className = '';
		controls.replaceChildren();
		if (view.outcome) {
			const { winner, reason } = view.outcome;
			const result = !winner ? '平局' : winner === view.viewer ? '胜利' : '败北';
			const reasons = { life_points: '基本分归零', deck_out: '抽卡不足', effect: '效果胜利', surrender: '投降' };
			controls.replaceChildren(element('h2', 'result', result), element('span', '', reasons[reason]));
		} else if (pending_error) {
			controls.textContent = '当前问题无法显示 · ' + pending_error;
		} else if (pending) {
			prompt(view, pending, indices => intent('reply', { indices }), intent);
		} else if (draft) {
			this.showSummon(draft);
		} else if (options.length || summonable.length || special_summonable.length) {
			this.offer(options, summonable, special_summonable);
		} else if (message.status === 'waiting' || view.turn_player !== view.viewer) {
			controls.className = 'waiting';
			controls.textContent = '等待对方操作';
		}
	}

	showSummon(draft) {
		const { card, action, candidates, position } = draft;
		const destinations = draft.destinations ?? draft.columns.map(column => monsterZone(this.view, column));
		const special = action === 'special_summon';
		const { method, routes = [] } = draft;
		const overlay = routes.findIndex(route => route.method === 'xyz_overlay');
		const standard = routes.findIndex(route => route.method === 'xyz');
		const firstMaterial = overlay >= 0 && !draft.selected.length &&
			(routes.length === 1 || (routes.length === 2 && standard >= 0));
		const labels = { rule: '召唤手续', effect: '自身效果', synchro: '同调召唤', xyz: '超量召唤', xyz_overlay: '叠放超量召唤', link: '连接召唤' };
		const selectRoute = index => this.intent('select_route', { index });
		controls.className = 'summon-draft';
		controls.append(element('h2', '', firstMaterial ? '选择超量素材' : labels[method] ?? actions[action]));
		targets.get(locationKey(card)).classList.add('summoning');
		if (firstMaterial) {
			chooseXyzMaterial(this.view, draft, standard, overlay, this.intent);
		} else if (routes.length && !method) {
			for (const [index, route] of routes.entries()) {
				controls.append(button(labels[route.method] + ' · ' + (index + 1), () => selectRoute(index)));
			}
		} else if (method === 'link' && draft.destination) {
			controls.append(element('span', '', '表侧攻击表示'), button('确认连接召唤', () => this.intent('confirm'), 'primary'));
		} else if (draft.destination) {
			const menu = element('div', 'positions');
			for (const [index, name] of draft.positions.entries()) {
				const choice = button(positions[name], () => this.intent('select_position', { index }), name);
				choice.setAttribute('aria-pressed', name === position);
				menu.append(choice);
			}
			controls.append(element('span', '', '选择表示形式'), menu);
			if (position) controls.append(button('确认特殊召唤', () => this.intent('confirm'), 'primary'));
		} else {
			let prompt = special ? '选择手牌' : '选择祭品';
			if (method === 'synchro') prompt = draft.selected.length ? '选择非调整' : '选择调整';
			if (method === 'link') {
				const count = draft.min === draft.max ? draft.min : draft.min + '–' + draft.max;
				controls.append(element('span', '', 'LINK-' + draft.rating + ' · 已选 ' + draft.selected.length + ' / ' + count + ' 只'));
				prompt = '选择连接素材';
			}
			if (method === 'xyz') prompt = '选择超量素材 · ' + draft.selected.length + ' / ' + draft.count;
			if (method === 'xyz_overlay') prompt = '选择要叠放的怪兽';
			controls.append(element('span', '', candidates.length ? prompt + (destinations.length ? '或落点' : '') : '选择落点'));
		}
		const toggle = (index, selected) => this.intent(special ? 'toggle_input' : 'toggle_tribute', { index, selected });
		if (!firstMaterial) highlight(candidates, index => toggle(index, false), special ? 'available' : 'tribute');
		for (const [index, location] of (draft.selected ?? draft.tributes).entries()) {
			const slot = targets.get(locationKey(location));
			slot.classList.add('available', 'released');
			slot.onclick = () => toggle(index, true);
			controls.append(undoCard(this.view, location, () => toggle(index, true)));
		}
		// 素材腾出的格可直接点选,撤回仍可在右侧进行。共享格不按同列主区定位。
		for (const [index, destination] of destinations.entries()) {
			const slot = targets.get(locationKey(destination));
			slot.classList.add('available', 'destination');
			if (draft.destination && locationKey(destination) === locationKey(draft.destination)) slot.classList.add('chosen');
			slot.onclick = () => this.intent(special ? 'select_destination' : 'select_column', { index });
		}
		if (!firstMaterial && (!routes.length || method)) controls.append(button('上一步', () => this.intent('undo')));
		controls.append(button('取消', () => this.intent('cancel')));
	}

	offer(options, summonable, specialSummonable) {
		for (const [index, card] of summonable.entries()) {
			const choices = new Map();
			for (const action of ['normal_summon', 'set_summon']) {
				choices.set(action, [{ item: { card }, submit: () => this.intent('begin_summon', { action, index }) }]);
			}
			this.sources.set(locationKey(card), choices);
		}
		for (const [index, card] of specialSummonable.entries()) {
			const key = locationKey(card);
			if (!this.sources.has(key)) this.sources.set(key, new Map());
			this.sources.get(key).set('special_summon', [{ item: { card }, submit: () => this.intent('begin_special_summon', { index }) }]);
		}
		const choices = options.map((item, index) => ({
			item,
			submit: () => {
				if (item.kind === 'declare_attack') showAttack(item);
				this.intent('choose', { index });
			},
		}));
		for (const [action, entries] of Map.groupBy(choices, ({ item }) => item.kind)) {
			if (action === 'advance_phase') {
				this.offerPhase(entries);
				continue;
			}
			const sources = Map.groupBy(entries, ({ item }) => locationKey(item.card ?? item.attacker));
			for (const [key, group] of sources) {
				if (!this.sources.has(key)) this.sources.set(key, new Map());
				this.sources.get(key).set(action, group);
			}
		}
		this.showMenu();
	}

	offerPhase(entries) {
		this.phaseNode.disabled = false;
		this.phaseNode.title = actions.advance_phase;
		this.phaseNode.onclick = () => {
			this.showMenu();
			controls.className = 'phase-menu';
			for (const { item: { destination }, submit } of entries) {
				const label = destination === 'end_turn' ? '结束回合' : phases[destination];
				controls.append(button(label, submit, 'primary'));
			}
		};
	}

	showMenu() {
		clearTargets();
		controls.className = '';
		controls.replaceChildren();
		for (const [key, choices] of this.sources) {
			const node = targets.get(key);
			for (const target of [node, node.pile].filter(Boolean)) {
				target.classList.add('action-available');
				for (const action of choices.keys()) target.classList.add('action-' + action);
			}
			node.onclick = () => this.showActions(node, choices);
		}
	}

	showActions(node, choices) {
		const menu = node.pile ? galleryActions : controls;
		if (!node.pile) {
			controls.className = 'card-menu';
			const bounds = node.getBoundingClientRect();
			controls.style.setProperty('--anchor', (bounds.left + bounds.width / 2) + 'px');
		}
		menu.replaceChildren();
		for (const [action, entries] of choices) {
			const attack = action === 'declare_attack';
			const immediate = entries.length === 1 && !destination(entries[0].item);
			const select = immediate ? entries[0].submit : () => this.showChoices(action, entries);
			menu.append(button(attack && immediate ? '直接攻击' : actions[action], () => {
				if (gallery.open) gallery.close();
				select();
			}, 'action-' + action));
		}
	}

	showChoices(action, entries) {
		const list = element('div', 'choices');
		const locations = entries.map(({ item }) => destination(item));
		const unique = locations.every(Boolean) && new Set(locations.map(locationKey)).size === entries.length;
		if (!unique) {
			for (const { item, submit } of entries) list.append(choiceButton(this.view, item, submit));
		}
		const attack = action === 'declare_attack';
		highlight(locations, index => entries[index].submit(), attack ? 'attack-target' : 'available');
		if (attack) targets.get(locationKey(entries[0].item.attacker)).classList.add('attacking');
		controls.className = 'action-choices';
		const prompt = attack ? '选择攻击对象' : '选择落点';
		const title = unique ? prompt : actions[action];
		controls.replaceChildren(element('h2', '', title), list);
	}
}
