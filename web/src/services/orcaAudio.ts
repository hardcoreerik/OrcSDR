import type { AudioStreamState } from '../types/orcsdr';

interface OrcAudioConnection {
  start(url: string): void;
  stop(): void;
}

interface OrcAudioGlobal {
  Connection: new (
    context: AudioContext,
    onState: (state: AudioStreamState) => void,
  ) => OrcAudioConnection;
}

declare global {
  interface Window {
    OrcAudio?: OrcAudioGlobal;
    webkitAudioContext?: typeof AudioContext;
  }
}

export class OrcWebAudioController {
  private context: AudioContext | null = null;
  private connection: OrcAudioConnection | null = null;
  private attempt = 0;
  private active = false;
  private onStateChange: (state: AudioStreamState) => void;

  constructor(onStateChange: (state: AudioStreamState) => void) {
    this.onStateChange = onStateChange;
  }

  start(): void {
    const OrcAudio = window.OrcAudio;
    if (!OrcAudio) {
      this.active = false;
      this.onStateChange('error');
      return;
    }

    this.active = true;
    const myAttempt = ++this.attempt;
    this.onStateChange('connecting');

    try {
      if (!this.context) {
        const Ctx = window.AudioContext || window.webkitAudioContext;
        if (!Ctx) {
          this.active = false;
          this.onStateChange('error');
          return;
        }
        this.context = new Ctx();
        this.connection = new OrcAudio.Connection(this.context, (state) => {
          if (state === 'error') {
            this.active = false;
          }
          this.onStateChange(state);
        });
      }

      this.context
        .resume()
        .then(() => {
          if (!this.active || myAttempt !== this.attempt || !this.context || !this.connection) {
            return;
          }
          if (this.context.state !== 'running') {
            this.active = false;
            this.onStateChange('error');
            return;
          }
          const proto = window.location.protocol === 'https:' ? 'wss://' : 'ws://';
          this.connection.start(`${proto}${window.location.host}/api/audio/stream`);
        })
        .catch(() => {
          if (myAttempt === this.attempt) {
            this.active = false;
            this.onStateChange('error');
          }
        });
    } catch {
      this.active = false;
      this.onStateChange('error');
    }
  }

  stop(): void {
    this.active = false;
    this.attempt += 1;
    if (this.connection) {
      this.connection.stop();
    }
    this.onStateChange('off');
  }

  isActive(): boolean {
    return this.active;
  }
}
