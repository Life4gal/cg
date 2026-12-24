import { link, mkdir, readdir, rename, stat, writeFile } from 'node:fs/promises';
import { resolve } from 'node:path';
import { DatabaseSync } from 'node:sqlite';
import { scenarios, fixtures } from '../src/render/web/scenarios.mjs';

// 仅在更新测试卡池时运行。导入卡名、卡文和对应卡图，不读取规则数据。
const source = process.argv[2];
if (!source) {
	throw new Error('请指定含 cards.cdb 和 pics 的资源目录');
}
const scripts = resolve(import.meta.dirname, '../cards');
const assets = resolve(import.meta.dirname, 'assets');
const pictures = resolve(assets, 'pics');
const codes = new Set((await readdir(scripts))
	.filter(file => /^\d+\.json$/.test(file))
	.map(file => file.slice(0, -5)));
// 测试卡库也有虚构夹具，只导入实际用于网页演练的卡片。
for (const { decks, extra_decks = [] } of scenarios.values()) {
	for (const deck of [...decks, ...extra_decks]) {
		for (const code of deck) if (!fixtures.has(code)) codes.add(String(code));
	}
}

function readTexts() {
	const database = new DatabaseSync(resolve(source, 'cards.cdb'), { readOnly: true });
	try {
		const query = database.prepare('SELECT name, desc FROM texts WHERE id = ?');
		const texts = {};
		for (const code of codes) {
			const entry = query.get(Number(code));
			if (!entry?.name || typeof entry.desc !== 'string') {
				throw new Error('缺少卡片文本 ' + code);
			}
			texts[code] = entry;
		}
		return texts;
	} finally {
		database.close();
	}
}

async function linkPicture(code) {
	const original = resolve(source, 'pics', code + '.jpg');
	const target = resolve(pictures, code + '.jpg');
	try {
		await link(original, target);
	} catch (error) {
		if (error.code !== 'EEXIST') throw error;
		const input = await stat(original, { bigint: true });
		const existing = await stat(target, { bigint: true });
		if (existing.dev !== input.dev || existing.ino !== input.ino) {
			throw new Error('目标位置已有其他卡图 ' + target);
		}
	}
}

const texts = readTexts();
await mkdir(pictures, { recursive: true });
for (const code of codes) await linkPicture(code);
const output = resolve(assets, 'cards.zh-CN.json');
const temporary = output + '.' + process.pid + '.tmp';
await writeFile(temporary, (JSON.stringify(texts, null, '\t') + '\n').replaceAll('\n', '\r\n'), { flag: 'wx' });
await rename(temporary, output);
console.log('已导入 ' + codes.size + ' 张卡的中文文本和卡图');
