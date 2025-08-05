import { stripIndents } from 'common-tags';
import dayjs from 'dayjs';
import duration from 'dayjs/plugin/duration';
import { DexareClient } from 'dexare';
import Eris from 'eris';
import { customAlphabet, nanoid } from 'nanoid';
import { ButtonStyle, ComponentType, EditMessageOptions, MessageFlags, SeparatorSpacingSize } from 'slash-create';

import type { CraigBot, CraigBotConfig } from '../../bot';
import { onRecordingEnd, onRecordingStart } from '../../influx';
import { prisma } from '../../prisma';
import { getSelfMember, ParsedRewards, wait } from '../../util';
import type SlashModule from '../slash';
import type RecorderModule from '.';
import AudioServiceClient, { RecordingEvent, TranscriptionResult } from './audio_service_client';

dayjs.extend(duration);

const alphabet = '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz';
const recNanoid = customAlphabet(alphabet, 12);
const recIndicator = / *!?\[RECORDING\] */;

export enum EnhancedRecordingState {
  IDLE,
  CONNECTING,
  RECORDING,
  TRANSCRIBING,
  ERROR,
  ENDED
}

export interface TranscriptionSegment {
  start: number;
  end: number;
  text: string;
  confidence: number;
  track: 'A' | 'B';
}

export default class EnhancedRecording {
  recorder: RecorderModule<DexareClient<CraigBotConfig>>;
  audioServiceClient: AudioServiceClient;
  id = recNanoid();
  accessKey = nanoid(6);
  deleteKey = nanoid(6);
  ennuiKey = nanoid(6);
  channel: Eris.StageChannel | Eris.VoiceChannel;
  user: Eris.User;
  active = false;
  started = false;
  closing = false;
  autorecorded = false;
  state: EnhancedRecordingState = EnhancedRecordingState.IDLE;
  stateDescription?: string;

  messageChannelID: string | null = null;
  messageID: string | null = null;
  startTime: [number, number] | null = null;
  startedAt: Date | null = null;
  createdAt = new Date();
  logs: string[] = [];
  lastMessageError: Error | null = null;
  rewards: ParsedRewards | null = null;

  // Enhanced features
  transcriptionSegments: TranscriptionSegment[] = [];
  currentTrack: 'A' | 'B' = 'A';
  trackSwitchCount = 0;
  totalTranscriptionTime = 0;
  silenceDetectionEnabled = true;
  transcriptionEnabled = true;

  // Timing and monitoring
  timeout: any;
  usageInterval: any;
  sizeLimit = 0;
  lastSize = 0;
  usedMinutes = 0;
  unusedMinutes = 0;
  latency: number | null = null;
  silenceWarned = false;
  maintenceWarned = false;
  latencyWarned = false;
  zeroPacketWarned = false;

  constructor(
    recorder: RecorderModule<DexareClient<CraigBotConfig>>, 
    audioServiceClient: AudioServiceClient,
    channel: Eris.StageChannel | Eris.VoiceChannel, 
    user: Eris.User, 
    auto = false
  ) {
    this.recorder = recorder;
    this.audioServiceClient = audioServiceClient;
    this.channel = channel;
    this.user = user;
    this.autorecorded = auto;
    this.sizeLimit = this.recorder.client.config.craig.sizeLimit;

    // Set up audio service event listeners
    this.setupAudioServiceListeners();
  }

  private setupAudioServiceListeners(): void {
    this.audioServiceClient.on('recordingEvent', (event: RecordingEvent) => {
      if (event.guild_id === this.channel.guild.id) {
        this.handleRecordingEvent(event);
      }
    });

    this.audioServiceClient.on('transcriptionResult', (result: TranscriptionResult) => {
      if (result.recording_id === this.id) {
        this.handleTranscriptionResult(result);
      }
    });

    this.audioServiceClient.on('serviceError', (error: any) => {
      this.recorder.logger.error(`Audio service error for recording ${this.id}:`, error);
      this.state = EnhancedRecordingState.ERROR;
      this.stateDescription = 'Audio service encountered an error. Recording may be incomplete.';
      this.updateMessage();
    });
  }

  async sanityCheckIdClashing() {
    // Realistically, this should never happen, but just in case
    if (await prisma.recording.count({ where: { id: this.id } })) {
      this.id = recNanoid();
      await this.sanityCheckIdClashing();
    }
  }

  async sendWarning(text: string, pushToActivity = true) {
    if (pushToActivity) this.pushToActivity(`⚠️ ${text}`);

    if (this.messageChannelID && this.messageID) {
      const okay = await this.recorder.client.bot
        .createMessage(this.messageChannelID, {
          messageReference: {
            channelID: this.messageChannelID,
            messageID: this.messageID
          },
          content: `⚠️ <@${this.user.id}>: ${text}`,
          allowedMentions: {
            users: [this.user.id],
            roles: false,
            everyone: false
          }
        })
        .then(() => true)
        .catch(() => false);

      if (okay) return;
    }

    const dmChannel = await this.user.getDMChannel().catch(() => null);
    if (dmChannel) await dmChannel.createMessage(`⚠️ Warning for recording \`${this.id}\`: ${text}`).catch(() => null);
  }

  async start(parsedRewards: ParsedRewards, webapp = false) {
    await this.sanityCheckIdClashing();

    this.recorder.logger.info(`Starting enhanced recording ${this.id} by ${this.user.username}#${this.user.discriminator} (${this.user.id})`);
    this.state = EnhancedRecordingState.CONNECTING;

    try {
      // Check if audio service is connected
      if (!this.audioServiceClient.isConnected()) {
        throw new Error('Audio service is not connected');
      }

      // Start recording via audio service
      const success = await this.audioServiceClient.startRecording({
        guild_id: this.channel.guild.id,
        channel_id: this.channel.id,
        user_id: this.user.id,
        config: {
          silence_threshold_ms: 3000, // 3 seconds
          transcription_enabled: this.transcriptionEnabled,
          output_format: 'dual_channel'
        }
      });

      if (!success) {
        throw new Error('Failed to start recording via audio service');
      }

      this.state = EnhancedRecordingState.RECORDING;
    } catch (e) {
      this.recorder.logger.error(
        `Failed to start enhanced recording for ${this.channel.name} (${this.channel.id}) in ${this.channel.guild.name} (${this.channel.guild.id}) by ${this.user.username}#${this.user.discriminator} (${this.user.id})`,
        e
      );
      this.state = EnhancedRecordingState.ERROR;
      this.stateDescription =
        'Failed to start recording. The audio service may be unavailable. Try again later.';
      await this.stop(true);
      await this.pushToActivity('Failed to start recording!');

      // If the last message update errored & we can still use the message, retry once
      if (this.lastMessageError && this.messageID) await this.updateMessage();
      return;
    }

    this.startTime = process.hrtime();
    this.startedAt = new Date();

    const { tier, rewards } = parsedRewards;
    this.rewards = { tier, rewards };
    if (rewards.sizeLimitMult) this.sizeLimit *= rewards.sizeLimitMult;

    // Set up timeout
    this.timeout = setTimeout(async () => {
      if (this.state !== EnhancedRecordingState.RECORDING) return;
      this.writeToLog('Timeout reached, stopping recording');
      this.stateDescription = `⚠️ You've reached the maximum time limit of ${rewards.recordHours} hours for this recording.`;
      this.sendWarning(`You've reached the maximum time limit of ${rewards.recordHours} hours for this recording.`, false);
      await this.stop();
    }, rewards.recordHours * 60 * 60 * 1000);

    // Set up usage monitoring
    this.usageInterval = setInterval(async () => {
      if (this.state !== EnhancedRecordingState.RECORDING) return;
      
      // For enhanced recording, we monitor via audio service events
      this.usedMinutes++;
      
      if (this.unusedMinutes >= 5 && !this.silenceWarned) {
        this.silenceWarned = true;
        this.sendWarning(
          "Hello? I haven't detected any activity for five minutes. The dual-channel recording is still active. Make sure to stop the recording if you are done!"
        );
      }
    }, 60000);

    this.active = true;
    this.started = true;
    await this.playNowRecording();
    this.updateMessage();

    await prisma.recording.create({
      data: {
        id: this.id,
        accessKey: this.accessKey,
        deleteKey: this.deleteKey,
        userId: this.user.id,
        channelId: this.channel.id,
        guildId: this.channel.guild.id,
        clientId: this.recorder.client.bot.user.id,
        shardId: (this.recorder.client as unknown as CraigBot).shard!.id ?? -1,
        rewardTier: tier,
        autorecorded: this.autorecorded,
        expiresAt: new Date(this.startedAt.valueOf() + rewards.downloadExpiryHours * 60 * 60 * 1000),
        createdAt: this.startedAt
      }
    });

    onRecordingStart(this.user.id, this.channel.guild.id, this.autorecorded);
  }

  async stop(internal = false, userID?: string) {
    try {
      clearTimeout(this.timeout);
      clearInterval(this.usageInterval);
      this.active = false;
      
      this.recorder.logger.info(
        `Stopping enhanced recording ${this.id} by ${this.user.username}#${this.user.discriminator} (${this.user.id})${internal ? ' internally' : ''}${
          userID ? ` by ${userID}` : ''
        }`
      );

      if (!internal) {
        this.state = EnhancedRecordingState.ENDED;
        if (userID) this.pushToActivity(`Recording stopped by <@${userID}>.`);
        else this.updateMessage();
      }

      // Stop recording via audio service
      if (this.audioServiceClient.isConnected()) {
        await this.audioServiceClient.stopRecording(this.channel.guild.id);
      }

      this.closing = true;
      await wait(200);

      this.recorder.recordings.delete(this.channel.guild.id);

      if (this.rewards && this.startedAt && this.started)
        await prisma.recording
          .upsert({
            where: { id: this.id },
            update: { endedAt: new Date() },
            create: {
              id: this.id,
              accessKey: this.accessKey,
              deleteKey: this.deleteKey,
              userId: this.user.id,
              channelId: this.channel.id,
              guildId: this.channel.guild.id,
              clientId: this.recorder.client.bot.user.id,
              shardId: (this.recorder.client as unknown as CraigBot).shard!.id ?? -1,
              rewardTier: this.rewards.tier,
              autorecorded: this.autorecorded,
              expiresAt: new Date(this.startedAt.valueOf() + this.rewards.rewards.downloadExpiryHours * 60 * 60 * 1000),
              createdAt: this.startedAt,
              endedAt: new Date()
            }
          })
          .catch((e) => this.recorder.logger.error(`Error writing end date to recording ${this.id}`, e));

      if (this.startedAt && this.startTime) {
        const timestamp = process.hrtime(this.startTime!);
        const time = timestamp[0] * 1000 + timestamp[1] / 1000000;
        await onRecordingEnd(this.user.id, this.channel.guild.id, this.startedAt, time, this.autorecorded, false, false).catch(() => {});
      }

      if (this.started)
        await this.uploadToDrive().catch((e) => this.recorder.logger.error(`Failed to upload recording ${this.id} to ${this.user.id}`, e));
    } catch (e) {
      // This is pretty bad, make sure to clean up any reference
      this.recorder.logger.error(`Failed to stop enhanced recording ${this.id} by ${this.user.username}#${this.user.discriminator} (${this.user.id})`, e);
      this.recorder.recordings.delete(this.channel.guild.id);
    }
  }

  private handleRecordingEvent(event: RecordingEvent): void {
    switch (event.type) {
      case 'track_switch':
        this.currentTrack = event.data.to_track === 'track_a' ? 'A' : 'B';
        this.trackSwitchCount++;
        this.pushToActivity(`🔄 Switched to Track ${this.currentTrack} (${this.trackSwitchCount} switches total)`);
        this.updateMessage();
        break;

      case 'silence_detected':
        this.pushToActivity('🔇 Silence detected, preparing for track switch...');
        break;

      case 'transcription_started':
        this.state = EnhancedRecordingState.TRANSCRIBING;
        this.pushToActivity(`📝 Started transcribing Track ${event.data.track.toUpperCase()}`);
        this.updateMessage();
        break;

      case 'error':
        this.state = EnhancedRecordingState.ERROR;
        this.stateDescription = `Error: ${event.data.message}`;
        this.pushToActivity(`❌ Recording error: ${event.data.message}`);
        this.updateMessage();
        break;
    }
  }

  private handleTranscriptionResult(result: TranscriptionResult): void {
    this.state = EnhancedRecordingState.RECORDING; // Back to recording after transcription

    // Add transcription segments
    if (result.segments) {
      for (const segment of result.segments) {
        this.transcriptionSegments.push({
          start: segment.start,
          end: segment.end,
          text: segment.text,
          confidence: result.confidence,
          track: result.track_name.includes('track_a') ? 'A' : 'B'
        });
      }
    }

    this.totalTranscriptionTime += result.segments?.reduce((total, seg) => total + (seg.end - seg.start), 0) || 0;

    this.pushToActivity(
      `✅ Transcription complete for Track ${result.track_name.includes('track_a') ? 'A' : 'B'}: "${result.text.substring(0, 100)}${result.text.length > 100 ? '...' : ''}"`
    );
    this.updateMessage();

    // Log transcription result
    this.writeToLog(`Transcription (Track ${result.track_name.includes('track_a') ? 'A' : 'B'}): ${result.text}`);
  }

  // Enhanced message display
  getEnhancedStatusEmbed(): any {
    const embed = this.getStatusEmbed();
    
    // Add enhanced information
    if (this.state === EnhancedRecordingState.RECORDING || this.state === EnhancedRecordingState.TRANSCRIBING) {
      embed.fields = embed.fields || [];
      
      embed.fields.push({
        name: '🎙️ Dual Channel Status',
        value: stripIndents`
          Current Track: **${this.currentTrack}**
          Track Switches: **${this.trackSwitchCount}**
          Transcription: **${this.transcriptionEnabled ? 'Enabled' : 'Disabled'}**
        `,
        inline: true
      });

      if (this.transcriptionSegments.length > 0) {
        const recentTranscriptions = this.transcriptionSegments
          .slice(-3)
          .map(seg => `**Track ${seg.track}**: ${seg.text.substring(0, 50)}${seg.text.length > 50 ? '...' : ''}`)
          .join('\n');

        embed.fields.push({
          name: '📝 Recent Transcriptions',
          value: recentTranscriptions || 'No transcriptions yet',
          inline: false
        });
      }

      if (this.totalTranscriptionTime > 0) {
        embed.fields.push({
          name: '⏱️ Transcription Stats',
          value: stripIndents`
            Total Segments: **${this.transcriptionSegments.length}**
            Total Time: **${Math.round(this.totalTranscriptionTime)}s**
            Avg Confidence: **${Math.round(this.getAverageConfidence() * 100)}%**
          `,
          inline: true
        });
      }
    }

    return embed;
  }

  private getAverageConfidence(): number {
    if (this.transcriptionSegments.length === 0) return 0;
    const total = this.transcriptionSegments.reduce((sum, seg) => sum + seg.confidence, 0);
    return total / this.transcriptionSegments.length;
  }

  // Placeholder methods that would need to be implemented based on the original Recording class
  private async playNowRecording(): Promise<void> {
    // Implementation would depend on the original Recording class
  }

  private pushToActivity(message: string): void {
    this.logs.push(`${new Date().toISOString()}: ${message}`);
    // Additional activity logging logic
  }

  private writeToLog(message: string): void {
    this.logs.push(`${new Date().toISOString()}: ${message}`);
  }

  private async updateMessage(): Promise<void> {
    // Implementation would depend on the original Recording class
    // This would update the Discord message with the enhanced status
  }

  private getStatusEmbed(): any {
    // Implementation would depend on the original Recording class
    // This would return the basic status embed
    return {};
  }

  private async uploadToDrive(): Promise<void> {
    // Implementation would depend on the original Recording class
  }
}