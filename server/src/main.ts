import { createApp } from './app.ts';
import { Fan } from './core.ts';

const env = process.env;
const password = env.MQTT_PASSWORD ?? env.MQTT_PASSWORD_SERVER;
if (!password) {
  console.error('MQTT_PASSWORD (or MQTT_PASSWORD_SERVER) is required.');
  process.exit(1);
}

const fan = new Fan({
  url: env.MQTT_URL ?? 'mqtt://localhost:1883',
  username: env.MQTT_USERNAME ?? 'server',
  password,
});
const allowedHosts = (env.ALLOWED_HOSTS ?? '').toLowerCase().split(/[\s,]+/).filter(Boolean);
const app = createApp({ fan, allowedHosts });
const port = Number(env.PORT ?? 8790);
const bind = env.BIND ?? '0.0.0.0';
app.server.listen(port, bind, () => console.log(`googly-fan on http://${bind}:${port}`));

for (const signal of ['SIGINT', 'SIGTERM'] as const) {
  process.once(signal, () => void Promise.all([app.close(), fan.close()]).then(() => process.exit(0)));
}
