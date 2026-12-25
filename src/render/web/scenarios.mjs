// 仅供本机启动器使用。浏览器只读取演练说明,开局配置和卡库路径留在本机。
const deck = [8240199, 71039903, 2295440, 97017120, 55144522, 89631139, 83764718, 33508719,
	97017120, 8240199, 71039903, 2295440, 89631139, 97017120, 71039903, 8240199];
const judgment = 41420027, rat = 97017120, alternative = 38517737, blue = 89631139, cyber = 70095154;
const tuner = 87979586, dragon = 43096270, star = 44508094;
const guard = 21615956, servant = 32274490, rock = 13039848, formula = 50091196;
const setup = 70500079, ufo = 7602840, antares = 42391240, nova = 58069384, infinity = 10443957;

const codeTalker = 53413628, decode = 1861629, ip = 65741786;
const linkDeck = [setup, rat, setup, rat, setup, cyber, cyber, ufo, ufo, ufo, rat, rat, setup];

// 自制演练卡与实卡分开,不占用原版数据库中的卡文或卡图
export const fixtures = new Map([
	[setup, { name: '超量演练 · 铺场', desc: '仅供演练的通常魔法。从手牌、卡组选择 5 只怪兽，依次表侧攻击表示特殊召唤。', fixture: true }],
]);

const synchro = [tuner, dragon, tuner, dragon, tuner, dragon];

export const scenarios = new Map([
	['default', { cards: 'cards', decks: [deck, deck], extra_decks: [[23995346], [23995346]] }],
	['special', {
		cards: 'cards',
		decks: [[judgment, rat, judgment, rat, judgment, rat], [alternative, blue, cyber, alternative, blue, cyber]],
		guide: {
			title: '手牌特殊召唤',
			steps: [
				'先手盖放神之宣告，通常召唤巨大老鼠，结束回合。',
				'后手选择青眼亚白龙，选青眼白龙后取消。重新选卡、落点和表示，确认特召。',
				'先手用神之宣告无效召唤。后手可先特召电子龙，再试另一张亚白龙。',
			],
		},
	}],
	['synchro', {
		cards: 'tests/cards', decks: [synchro, synchro], extra_decks: [[star, star], [star]],
		guide: {
			title: '主动同调',
			steps: [
				'先手通常召唤曼陀罗天使号手，点击场地中央的阶段按钮结束回合。后手直接结束回合。',
				'先手通常召唤紫翠玉龙。场上有表侧的 4 星调整和 4 星非调整后，打开己方额外卡组，点选星尘龙，再点击特殊召唤。',
				'依次选调整和非调整，可先撤回重选。选素材原格或额外怪兽区，选表示并确认。本局只实现星尘龙的召唤手续。',
			],
		},
	}],
	['formula', {
		cards: 'tests/cards',
		decks: [[guard, servant, rock, rock, guard, servant, rock, rock], Array(10).fill(rock)],
		extra_decks: [[formula, star, star], []],
		guide: {
			title: '方程式同调士②',
			steps: [
				'先手分四个己方回合通召两只岩石巨兵、炎狱护卫龙和白骨，可优先召唤岩石巨兵。后手前三个回合各通召一只岩石巨兵。双方都不攻击。',
				'先手用炎狱护卫龙和白骨同调召唤方程式同调士，选额外怪兽区，结束回合。',
				'后手直接进入结束阶段。先手在响应提示中发动方程式②，选星尘龙并确认。本局未实现方程式①和星尘龙的效果。',
				'方程式已锁定。选两只岩石巨兵，确认素材后选格。可刷新页面核对高亮，再选表示。',
			],
		},
	}],
	['link', {
		cards: ['tests/cards', 'cards'],
		decks: [Array(8).fill(judgment), linkDeck],
		extra_decks: [[], [codeTalker, decode, decode]],
		guide: {
			title: '解码语者 · 连接召唤',
			steps: [
				'先手盖放一张神之宣告，结束回合。后手发动铺场魔法，先手放过。依次把两只电子龙放在左起第 1、2 格，三只飞碟机人放在第 3 至 5 格。',
				'用两只电子龙连接召唤码语者，放在后手左侧额外怪兽区。先手放过。',
				'选解码语者。试选码语者与一只飞碟机人，可选落点或再加一只。按卡名撤回后，改选三只飞碟机人，只能放在码语者下方。先手用神之宣告无效召唤。',
				'后手通常召唤巨大老鼠，再用它和码语者召唤另一张解码语者。演练仅验证连接手续，未实现连接怪兽的具体效果。',
			],
		},
	}],
	['ip', {
		cards: ['tests/cards', 'cards'],
		decks: [Array(8).fill(judgment), linkDeck],
		extra_decks: [[], [ip, decode, decode]],
		guide: {
			title: 'I:P 百变莱娜 · 效果后连接召唤',
			steps: [
				'先手盖放神之宣告，结束回合。后手发动铺场魔法，先手放过。依次放置两只电子龙和三只飞碟机人。',
				'后手用两只电子龙连接召唤 I:P 百变莱娜，先手放过。后手结束回合。',
				'先手尝试结束主要阶段，后手发动 I:P ①，选择一张解码语者。本局只实现 I:P 的①。',
				'必选的 I:P 已锁定。点一只飞碟机人后可直接确认，也能追加一只或撤回。确认后选择额外怪兽区，先手可用神之宣告无效召唤。',
			],
		},
	}],
	['wonder', {
		cards: ['tests/cards', 'cards'],
		decks: [Array(8).fill(judgment), [73860462, setup, setup, setup, setup, cyber, cyber, ufo, ufo, antares]],
		extra_decks: [[], [nova, infinity, infinity]],
		guide: {
			title: '奇妙超量 · 对方回合的超量召唤',
			steps: [
				'先手盖放神之宣告并结束回合。后手盖放奇妙超量，发动“超量演练 · 铺场”，先手放过。',
				'后手选齐五只怪兽，依次放置。用两只电子龙超量召唤新星，先手放过。后手结束回合。',
				'先手尝试结束主要阶段，后手发动奇妙超量。先手可用神之宣告无效陷阱发动，本次先放过。',
				'后手选一张无限，再确认常规或叠放手续。选材可以撤回，确认手续后不能改选另一条。',
				'选择落点和表示形式。此时先手可以无效召唤。放过后，点击素材数量检查素材及持有者。',
			],
		},
	}],
	['infinity', {
		cards: ['tests/cards', 'cards'],
		decks: [[...Array(4).fill(judgment), ...Array(4).fill(55144522)], [setup, setup, setup, setup, setup, cyber, cyber, ufo, ufo, antares]],
		extra_decks: [[], [nova, infinity, infinity]],
		guide: {
			title: '电子龙·无限 · 双路线超量与取除素材',
			steps: [
				'先手盖放一张神之宣告，结束回合。后手发动“超量演练 · 铺场”。先手在魔法和新星召唤时均放过。',
				'后手选齐 5 只怪兽，按右侧卡名依次选择落点。用两只电子龙超量召唤新星，放在素材原格。',
				'点选额外卡组的一张无限。点紫框新星可确认叠放，或点青框选三只 6 星怪兽。撤回全部素材后可以重选。',
				'先手用神之宣告无效第一次召唤，后手用另一张无限试剩余路线。点素材数量查看归属，随后结束回合。',
				'先手发动强欲之壶。后手连锁无限，点选一张素材支付代价。无限的攻击力随素材减少而下降 200，强欲之壶的发动被无效。本局仅实现无限①③。',
			],
		},
	}],
]);
