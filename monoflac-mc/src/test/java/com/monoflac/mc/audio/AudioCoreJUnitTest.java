package com.monoflac.mc.audio;

import org.junit.jupiter.api.Test;

/**
 * JUnit 5 entry point running all 13 audio core unit & integration tests via {@code ./gradlew test}.
 */
class AudioCoreJUnitTest {

    @Test
    void runAudioCoreSuite() throws Exception {
        AudioCoreTest.runAll();
    }
}
