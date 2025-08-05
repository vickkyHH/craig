import WebSocket from 'ws';
import { EventEmitter } from 'events';
import { DexareClient } from 'dexare';
import type { CraigBotConfig } from '../../bot';

export interface AudioServiceConfig {
  host: string;
  port: number;
  reconnectInterval: number;
  maxReconnectAttempts: number;
}

export interface StartRecordingRequest {
  guild_id: string;
  channel_id: string;
  user_id: string;
  config?: {
    silence_threshold_ms?: number;
    transcription_enabled?: boolean;
    output_format?: string;
  };
}

export interface RecordingEvent {
  type: string;
  guild_id: string;
  data?: any;
}

export interface TranscriptionResult {
  recording_id: string;
  track_name: string;
  text: string;
  confidence: number;
  segments: Array<{
    start: number;
    end: number;
    text: string;
  }>;
}

export default class AudioServiceClient extends EventEmitter {
  private ws: WebSocket | null = null;
  private config: AudioServiceConfig;
  private client: DexareClient<CraigBotConfig>;
  private reconnectAttempts = 0;
  private reconnectTimer: NodeJS.Timeout | null = null;
  private connected = false;
  private pendingRequests = new Map<string, { resolve: Function; reject: Function; timeout: NodeJS.Timeout }>();

  constructor(client: DexareClient<CraigBotConfig>, config: AudioServiceConfig) {
    super();
    this.client = client;
    this.config = {
      reconnectInterval: 5000,
      maxReconnectAttempts: 10,
      ...config
    };
  }

  async connect(): Promise<void> {
    return new Promise((resolve, reject) => {
      const url = `ws://${this.config.host}:${this.config.port}`;
      this.client.logger.info(`Connecting to audio service at ${url}`);

      this.ws = new WebSocket(url);

      this.ws.on('open', () => {
        this.client.logger.info('Connected to audio service');
        this.connected = true;
        this.reconnectAttempts = 0;
        this.emit('connected');
        resolve();
      });

      this.ws.on('message', (data: WebSocket.Data) => {
        try {
          const message = JSON.parse(data.toString());
          this.handleMessage(message);
        } catch (error) {
          this.client.logger.error('Failed to parse audio service message:', error);
        }
      });

      this.ws.on('close', (code: number, reason: string) => {
        this.client.logger.warn(`Audio service connection closed: ${code} ${reason}`);
        this.connected = false;
        this.emit('disconnected', code, reason);
        this.scheduleReconnect();
      });

      this.ws.on('error', (error: Error) => {
        this.client.logger.error('Audio service connection error:', error);
        this.emit('error', error);
        if (!this.connected) {
          reject(error);
        }
      });

      // Connection timeout
      setTimeout(() => {
        if (!this.connected) {
          reject(new Error('Connection timeout'));
        }
      }, 10000);
    });
  }

  disconnect(): void {
    if (this.reconnectTimer) {
      clearTimeout(this.reconnectTimer);
      this.reconnectTimer = null;
    }

    if (this.ws) {
      this.ws.close();
      this.ws = null;
    }

    this.connected = false;
    this.rejectPendingRequests(new Error('Client disconnected'));
  }

  async startRecording(request: StartRecordingRequest): Promise<boolean> {
    const message = {
      type: 'start_recording',
      ...request
    };

    const response = await this.sendRequest(message);
    return response.success === true;
  }

  async stopRecording(guildId: string): Promise<boolean> {
    const message = {
      type: 'stop_recording',
      guild_id: guildId
    };

    const response = await this.sendRequest(message);
    return response.success === true;
  }

  async getStatus(): Promise<{
    active_recordings: string[];
    connection_count: number;
  }> {
    const message = {
      type: 'get_status'
    };

    return await this.sendRequest(message);
  }

  private async sendRequest(message: any, timeout = 30000): Promise<any> {
    return new Promise((resolve, reject) => {
      if (!this.connected || !this.ws) {
        reject(new Error('Not connected to audio service'));
        return;
      }

      const requestId = this.generateRequestId();
      message.request_id = requestId;

      const timeoutHandle = setTimeout(() => {
        this.pendingRequests.delete(requestId);
        reject(new Error('Request timeout'));
      }, timeout);

      this.pendingRequests.set(requestId, {
        resolve,
        reject,
        timeout: timeoutHandle
      });

      try {
        this.ws.send(JSON.stringify(message));
      } catch (error) {
        this.pendingRequests.delete(requestId);
        clearTimeout(timeoutHandle);
        reject(error);
      }
    });
  }

  private handleMessage(message: any): void {
    // Handle responses to requests
    if (message.request_id && this.pendingRequests.has(message.request_id)) {
      const pending = this.pendingRequests.get(message.request_id)!;
      this.pendingRequests.delete(message.request_id);
      clearTimeout(pending.timeout);
      pending.resolve(message);
      return;
    }

    // Handle events
    switch (message.type) {
      case 'recording_event':
        this.emit('recordingEvent', message.data as RecordingEvent);
        break;

      case 'transcription_result':
        this.emit('transcriptionResult', message.data as TranscriptionResult);
        break;

      case 'voice_state_update':
        this.emit('voiceStateUpdate', message);
        break;

      case 'error':
        this.client.logger.error('Audio service error:', message.error);
        this.emit('serviceError', message.error);
        break;

      default:
        this.client.logger.debug('Unknown audio service message type:', message.type);
    }
  }

  private scheduleReconnect(): void {
    if (this.reconnectAttempts >= this.config.maxReconnectAttempts) {
      this.client.logger.error('Max reconnection attempts reached, giving up');
      this.emit('maxReconnectAttemptsReached');
      return;
    }

    this.reconnectAttempts++;
    const delay = this.config.reconnectInterval * Math.pow(2, this.reconnectAttempts - 1);

    this.client.logger.info(`Scheduling reconnection attempt ${this.reconnectAttempts} in ${delay}ms`);

    this.reconnectTimer = setTimeout(async () => {
      try {
        await this.connect();
      } catch (error) {
        this.client.logger.error('Reconnection failed:', error);
      }
    }, delay);
  }

  private rejectPendingRequests(error: Error): void {
    for (const [requestId, pending] of this.pendingRequests) {
      clearTimeout(pending.timeout);
      pending.reject(error);
    }
    this.pendingRequests.clear();
  }

  private generateRequestId(): string {
    return Math.random().toString(36).substring(2) + Date.now().toString(36);
  }

  isConnected(): boolean {
    return this.connected;
  }

  getConnectionState(): {
    connected: boolean;
    reconnectAttempts: number;
    pendingRequests: number;
  } {
    return {
      connected: this.connected,
      reconnectAttempts: this.reconnectAttempts,
      pendingRequests: this.pendingRequests.size
    };
  }
}