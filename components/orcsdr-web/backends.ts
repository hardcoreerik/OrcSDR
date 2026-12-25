// Picks and builds the receiver back end from ORCSDR_RECEIVER (see
// receiver-backend.ts). `auto` uses the bridge when its binary is installed,
// otherwise the simulator.

import { ReceiverBridge, findBridgeBinary } from './receiver.ts';
import { backendConfigFromEnv, type BackendConfig, type ReceiverBackend } from './receiver-backend.ts';
import { RtlTcpBackend } from './rtltcp-backend.ts';
import { SimBackend } from './sim-backend.ts';
import { Tab5SerialBackend } from './tab5-serial-backend.ts';

export function createBackend(cfg: BackendConfig = backendConfigFromEnv()): ReceiverBackend {
  let kind = cfg.kind;
  if (kind === 'auto') kind = findBridgeBinary() ? 'bridge' : 'sim';
  switch (kind) {
    case 'bridge':
      return new ReceiverBridge(cfg.bridgeBinary ? { binary: cfg.bridgeBinary } : {});
    case 'rtltcp': {
      const target = cfg.rtltcp ?? { host: '127.0.0.1', port: 1234 };
      return new RtlTcpBackend(target.host, target.port);
    }
    case 'tab5-serial':
      if (!cfg.tab5Port) throw new Error('ORCSDR_RECEIVER=tab5-serial needs ORCSDR_TAB5_PORT (for example COM5 or /dev/ttyACM0)');
      return new Tab5SerialBackend(cfg.tab5Port);
    case 'sim':
      return new SimBackend();
  }
}
