import { connect } from './socket.mjs';

const [port, session, ticket] = process.argv.slice(2);
const client = await connect(port, session, ticket);
await client.receive('bound');
await client.receive('update');
// 模拟收到开局消息后进程终止,跳过ACK和WebSocket关闭握手
process.exit(0);
