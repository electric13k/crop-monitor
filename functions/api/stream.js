export async function onRequestGet({ request, env }) {
  const url = new URL(request.url);
  const deviceId = url.searchParams.get('deviceId') || 'crop-monitor-01';
  const encoder = new TextEncoder();
  const started = Date.now();
  let previous = '';
  let timer;
  let controllerRef;

  const stream = new ReadableStream({
    start(controller) {
      controllerRef = controller;
      const tick = async () => {
        try {
          const latest = await env.CROP_KV.get(`latest:${deviceId}`, 'json');
          const serialized = latest ? JSON.stringify(latest) : '';
          if (serialized && serialized !== previous) {
            previous = serialized;
            controller.enqueue(encoder.encode(`event: reading\ndata: ${serialized}\n\n`));
          } else {
            controller.enqueue(encoder.encode(': heartbeat\n\n'));
          }
          if (Date.now() - started >= 25000) {
            controller.close();
            return;
          }
          timer = setTimeout(tick, 2500);
        } catch {
          try { controller.close(); } catch {}
        }
      };
      tick();
    },
    cancel() {
      if (timer) clearTimeout(timer);
      controllerRef = null;
    }
  });

  return new Response(stream, {
    headers: {
      'Content-Type': 'text/event-stream',
      'Cache-Control': 'no-cache, no-transform',
      'Connection': 'keep-alive',
      'X-Accel-Buffering': 'no'
    }
  });
}
