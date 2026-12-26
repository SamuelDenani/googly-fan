import type { IncomingMessage, ServerResponse } from 'node:http';
import { McpServer } from '@modelcontextprotocol/sdk/server/mcp.js';
import { StreamableHTTPServerTransport } from '@modelcontextprotocol/sdk/server/streamableHttp.js';
import { z } from 'zod';
import type { Speed } from './contract.ts';
import type { Fan, FanSnapshot } from './core.ts';

const result = ({ online, speed, pending }: FanSnapshot) => {
  const state = { online, speed, pending };
  return { content: [{ type: 'text' as const, text: JSON.stringify(state) }], structuredContent: state };
};

const outputSchema = {
  online: z.boolean(),
  speed: z.number().nullable(),
  pending: z.number().nullable(),
};

function buildServer(fan: Fan): McpServer {
  const server = new McpServer({ name: 'googly-fan', version: '1.0.0' });
  server.registerTool(
    'get_fan_state',
    {
      description:
        'Read the household fan. speed: 0 = off, 1 = low, 2 = high, confirmed by the board; null when unknown (offline).',
      outputSchema,
      annotations: { readOnlyHint: true },
    },
    async () => result(fan.snapshot()),
  );
  server.registerTool(
    'set_fan_speed',
    {
      description:
        'Set the household fan speed (0 = off, 1 = low, 2 = high). Waits up to 3 s for the board to confirm and returns the real state.',
      inputSchema: { speed: z.number().int().min(0).max(2) },
      outputSchema,
      annotations: { readOnlyHint: false, destructiveHint: false, idempotentHint: true },
    },
    async ({ speed }) => {
      try {
        return result(await fan.setSpeed(speed as Speed));
      } catch (error) {
        return { isError: true, content: [{ type: 'text' as const, text: (error as Error).message }] };
      }
    },
  );
  return server;
}

/** Stateless Streamable HTTP: a fresh server and transport per request. */
export async function handleMcp(fan: Fan, req: IncomingMessage, res: ServerResponse, body: unknown) {
  const server = buildServer(fan);
  const transport = new StreamableHTTPServerTransport({ sessionIdGenerator: undefined, enableJsonResponse: true });
  res.on('close', () => void server.close());
  await server.connect(transport);
  await transport.handleRequest(req, res, body);
}
