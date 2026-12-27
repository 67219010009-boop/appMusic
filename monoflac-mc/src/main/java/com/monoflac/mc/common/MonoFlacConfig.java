package com.monoflac.mc.common;

import net.neoforged.fml.loading.FMLPaths;
import net.neoforged.neoforge.common.ModConfigSpec;
import org.apache.commons.lang3.tuple.Pair;

import java.nio.file.Path;

public final class MonoFlacConfig {
    public static final Client CLIENT;
    public static final ModConfigSpec CLIENT_SPEC;

    public static final Server SERVER;
    public static final ModConfigSpec SERVER_SPEC;

    static {
        Pair<Client, ModConfigSpec> clientPair = new ModConfigSpec.Builder().configure(Client::new);
        CLIENT = clientPair.getLeft();
        CLIENT_SPEC = clientPair.getRight();

        Pair<Server, ModConfigSpec> serverPair = new ModConfigSpec.Builder().configure(Server::new);
        SERVER = serverPair.getLeft();
        SERVER_SPEC = serverPair.getRight();
    }

    private MonoFlacConfig() {
    }

    public static Path resolveMusicFolder() {
        String configured = CLIENT.musicFolderPath.get();
        if (configured == null || configured.isBlank()) {
            return FMLPaths.CONFIGDIR.get().resolve("monoflac").resolve("music");
        }
        return Path.of(configured.trim());
    }

    public static final class Client {
        public final ModConfigSpec.ConfigValue<String> musicFolderPath;
        public final ModConfigSpec.ConfigValue<String> ffmpegPath;
        public final ModConfigSpec.ConfigValue<String> ffprobePath;
        public final ModConfigSpec.BooleanValue hudEnabled;
        public final ModConfigSpec.BooleanValue showRomaji;
        public final ModConfigSpec.BooleanValue showThai;
        public final ModConfigSpec.BooleanValue showEnglish;
        public final ModConfigSpec.DoubleValue volume;
        public final ModConfigSpec.BooleanValue speakerMode;
        public final ModConfigSpec.BooleanValue eqEnabled;
        public final ModConfigSpec.ConfigValue<String> eqPreset;

        private Client(ModConfigSpec.Builder builder) {
            builder.push("library");
            musicFolderPath = builder
                    .comment("Folder containing audio files. Leave empty to use config/monoflac/music.")
                    .define("musicFolderPath", "");
            ffmpegPath = builder
                    .comment("Explicit path to ffmpeg executable. Leave empty to auto-detect.")
                    .define("ffmpegPath", "");
            ffprobePath = builder
                    .comment("Explicit path to ffprobe executable. Leave empty to auto-detect.")
                    .define("ffprobePath", "");
            builder.pop();

            builder.push("hud");
            hudEnabled = builder
                    .comment("Show the now-playing & synced lyrics HUD overlay.")
                    .define("hudEnabled", true);
            showRomaji = builder
                    .comment("Show romanized / romaji lyric lines when available.")
                    .define("showRomaji", true);
            showThai = builder
                    .comment("Show Thai translated lyric lines when available.")
                    .define("showThai", true);
            showEnglish = builder
                    .comment("Show English translated lyric lines when available.")
                    .define("showEnglish", false);
            builder.pop();

            builder.push("playback");
            volume = builder
                    .comment("Master playback volume (0.0 to 1.0, perceptual cubic taper).")
                    .defineInRange("volume", 0.8, 0.0, 1.0);
            speakerMode = builder
                    .comment("Broadcast playback in 3D speaker mode when paired or enabled.")
                    .define("speakerMode", false);
            eqEnabled = builder
                    .comment("Enable the 10-band biquad equalizer.")
                    .define("eqEnabled", false);
            eqPreset = builder
                    .comment("Active equalizer preset name (e.g. Flat, Clarity, Bass Boost, Vocal, Rock, Jazz, Classical, Acoustic, Electronic).")
                    .define("eqPreset", "Flat");
            builder.pop();
        }
    }

    public static final class Server {
        public final ModConfigSpec.DoubleValue maxStreamDistance;
        public final ModConfigSpec.IntValue maxBytesPerSecondPerPlayer;
        public final ModConfigSpec.BooleanValue allowMultiplayerAudio;

        private Server(ModConfigSpec.Builder builder) {
            builder.push("multiplayer");
            maxStreamDistance = builder
                    .comment("Maximum hearing distance in blocks for 3D multiplayer audio streams.")
                    .defineInRange("maxStreamDistance", 32.0, 8.0, 64.0);
            maxBytesPerSecondPerPlayer = builder
                    .comment("Maximum audio relay bandwidth in bytes per second allowed per broadcasting player.")
                    .defineInRange("maxBytesPerSecondPerPlayer", 32768, 4096, 262144);
            allowMultiplayerAudio = builder
                    .comment("Allow players to relay live audio streams to nearby players.")
                    .define("allowMultiplayerAudio", true);
            builder.pop();
        }
    }
}
