// 仅处理 stdin 指定的本地歌词文件；不访问网络，也不修改 QQ 音乐缓存。
import { readFileSync } from 'node:fs';
import { decryptQrc, parseQrcXml, toLrc } from './vendor/qrc/qrc2lrc.mjs';

const paths = JSON.parse(readFileSync(0, 'utf8'));
const results = paths.map(path => {
    try {
        const bytes = readFileSync(path);
        if (bytes.length > 2_000_000) throw new Error('歌词缓存文件过大');
        const plain = bytes.toString('utf8');
        const decoded = /^(?:\uFEFF)?(?:<\?xml|<QrcInfos|\[\d+[:,]|\[ti:|\[ar:)/.test(plain)
            ? plain : decryptQrc(bytes);
        const lines = parseQrcXml(decoded);
        const lrc = lines.some(line => Number.isFinite(line.start)) ? toLrc(lines) : decoded;
        return {path, lrc, lines: lines.filter(line => Number.isFinite(line.start)).map(line => ({
            time_ms: line.start, end_ms: line.end, text: line.text, words: line.words
        }))};
    } catch (error) {
        return {path, error: error.message};
    }
});
process.stdout.write(JSON.stringify(results));
