/*
 * Synthetic GE contract adapter for the pinned external JPCSP reference.
 * This file contains no copied JPCSP implementation or game/firmware data.
 */
import java.lang.reflect.Field;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

import jpcsp.Clock;
import jpcsp.Emulator;
import jpcsp.Memory;
import jpcsp.HLE.Modules;
import jpcsp.HLE.kernel.types.PspGeList;
import jpcsp.graphics.GEProfiler;
import jpcsp.graphics.GeCommands;
import jpcsp.graphics.GeContext;
import jpcsp.graphics.RE.software.RESoftware;
import jpcsp.graphics.RE.software.RendererExecutor;
import jpcsp.graphics.VideoEngine;

public final class GeContractFixture {
    private static final String SOURCE_REVISION = "cd20cf312b358b4260f26f6754f9c62926c70ba6";
    private static final String JAR_SHA256 = "cadccaf3c97bc9179b16ddcf5079a7ab81b3d6fc08010a756fb02ae5ecd2d56d";
    private static final int LIST_ADDRESS = 0x08800000;
    private static final int VERTEX_ADDRESS = 0x08802000;
    private static final int FRAMEBUFFER_ADDRESS = 0x04008000;
    private static final int FRAMEBUFFER_WIDTH = 512;
    private static final int REGION_WIDTH = 32;
    private static final int REGION_HEIGHT = 32;
    private static final int FRAMEBUFFER_GUARD_ROWS = 2;
    private static final int SENTINEL = 0xA5A5A5A5;
    private static final int SOURCE_GUARD = 0xDEADBEEF;
    private static final int TEXTURE_STORAGE_BASE = 0x08803000;
    private static final int TEXTURE_GUARD_WORDS = 4;
    private static final int TEXTURE_WIDTH = 8;
    private static final int TEXTURE_HEIGHT = 8;
    private static final int TEXTURE_STRIDE_WORDS = 16;
    private static final int TEXTURE_STORAGE_WORDS = TEXTURE_GUARD_WORDS +
            TEXTURE_STRIDE_WORDS * TEXTURE_HEIGHT + TEXTURE_GUARD_WORDS;
    private static final int TEXTURE_ADDRESS = TEXTURE_STORAGE_BASE + TEXTURE_GUARD_WORDS * 4;
    private static final int[] TRANSFER_PIXELS = { 0x12345678, 0x9ABCDEF0, 0x0F1E2D3C, 0xA5B6C7D8 };

    private static final class CommandEvent {
        final int address;
        final int word;

        CommandEvent(int address, int word) {
            this.address = address;
            this.word = word;
        }
    }

    private static final class ObservedGeList extends PspGeList {
        private final List<CommandEvent> commands = new ArrayList<CommandEvent>();
        private int logicalAddress;
        private boolean finishCallbackAttempted;
        private boolean syncCallbackAttempted;

        ObservedGeList(int id, int address) {
            super(id);
            logicalAddress = address;
        }

        @Override
        public synchronized int readNextInstruction() {
            int word = super.readNextInstruction();
            commands.add(new CommandEvent(logicalAddress, word));
            logicalAddress += 4;
            return word;
        }

        @Override
        public synchronized void undoRead(int count) {
            super.undoRead(count);
            for (int i = 0; i < count && !commands.isEmpty(); i++) {
                commands.remove(commands.size() - 1);
                logicalAddress -= 4;
            }
        }

        @Override
        public synchronized void setPc(int pc) {
            super.setPc(pc);
            while (!commands.isEmpty() && commands.get(commands.size() - 1).address >= pc) {
                commands.remove(commands.size() - 1);
            }
            logicalAddress = pc;
        }

        @Override
        public void pushFinishCallback(int argument) {
            finishCallbackAttempted = true;
        }

        @Override
        public void onGeListSyncDone() {
            syncCallbackAttempted = true;
        }
    }

    private static final class ObservedSoftwareRenderer extends RESoftware {
        private volatile int drawArraysCalls;
        private volatile boolean clearModeAtDraw;

        @Override
        public void drawArrays(int primitive, int first, int count) {
            drawArraysCalls++;
            if (context != null && context.clearMode) {
                clearModeAtDraw = true;
            }
            super.drawArrays(primitive, first, count);
        }
    }

    private static final class FixtureResult {
        String name;
        String fixtureClass;
        int transferStridePixels;
        boolean guardWordsPreserved;
        boolean sourceGuardWordsPreserved;
        int[] packet;
        int[] sourceWords;
        int[] destinationWords;
        int listStatus;
        int endPc;
        boolean listDone;
        boolean listFinished;
        boolean listEnded;
        boolean finishCallbackAttempted;
        boolean syncCallbackAttempted;
        boolean clearModeAtDraw;
        boolean framebufferGuardsPreserved;
        boolean textureContentsPreserved;
        boolean texturePaddingGuardsPreserved;
        boolean textureBoundaryGuardsPreserved;
        int[] textureStorageWords;
        int drawArraysCalls;
        int changedPixels;
        String framebufferSha256;
        final List<CommandEvent> commands = new ArrayList<CommandEvent>();
        final List<String> changedSamples = new ArrayList<String>();
        String error;
    }

    private static int command(int opcode, int argument) {
        return (opcode << 24) | (argument & 0x00FFFFFF);
    }

    private static int floatArgument(float value) {
        return (Float.floatToRawIntBits(value) >>> 8) & 0x00FFFFFF;
    }

    private static int texturePixel(int x, int y) {
        return 0xFF000000 | ((x * 17 + y * 13) << 16) | ((y * 31) << 8) | (x * 29);
    }

    private static int expectedTextureStorageWord(int index) {
        int texel = index - TEXTURE_GUARD_WORDS;
        if (texel >= 0) {
            int y = texel / TEXTURE_STRIDE_WORDS;
            int x = texel % TEXTURE_STRIDE_WORDS;
            if (y < TEXTURE_HEIGHT && x < TEXTURE_WIDTH) return texturePixel(x, y);
        }
        return SENTINEL;
    }

    private static void setPrivateField(Object target, String name, Object value) throws Exception {
        Field field = target.getClass().getDeclaredField(name);
        field.setAccessible(true);
        field.set(target, value);
    }

    private static void setEmulatorClock() throws Exception {
        Field field = Emulator.class.getDeclaredField("clock");
        field.setAccessible(true);
        field.set(null, new Clock());
    }

    private static int[] spritePacket(boolean clearMode) {
        List<Integer> words = new ArrayList<Integer>();
        words.add(command(GeCommands.BASE, 0x00080000));
        words.add(command(GeCommands.FBP, FRAMEBUFFER_ADDRESS & 0x00FFFFFF));
        words.add(command(GeCommands.FBW, FRAMEBUFFER_WIDTH));
        words.add(command(GeCommands.PSM, GeCommands.TPSM_PIXEL_STORAGE_MODE_32BIT_ABGR8888));
        words.add(command(GeCommands.SCISSOR1, 0));
        words.add(command(GeCommands.SCISSOR2, 31 | (31 << 10)));
        words.add(command(GeCommands.XSCALE, floatArgument(1.0f)));
        words.add(command(GeCommands.YSCALE, floatArgument(1.0f)));
        words.add(command(GeCommands.XPOS, floatArgument(0.0f)));
        words.add(command(GeCommands.YPOS, floatArgument(0.0f)));
        int vertexType = (1 << 23) | (3 << 7) | (7 << 2);
        words.add(command(GeCommands.VTYPE, vertexType));
        words.add(command(GeCommands.VADDR, VERTEX_ADDRESS & 0x00FFFFFF));
        if (clearMode) {
            words.add(command(GeCommands.CLEAR, 1 | (GeCommands.CLEAR_COLOR_BUFFER << 8)));
        }
        words.add(command(GeCommands.PRIM, (GeCommands.PRIM_SPRITES << 16) | 2));
        if (clearMode) {
            words.add(command(GeCommands.CLEAR, 0));
        }
        words.add(command(GeCommands.FINISH, 0));
        words.add(command(GeCommands.END, 0));

        int[] packet = new int[words.size()];
        for (int i = 0; i < packet.length; i++) {
            packet[i] = words.get(i);
        }
        return packet;
    }

    private static int[] transferPacket(int stridePixels) {
        int source = 0x08801000;
        int destination = FRAMEBUFFER_ADDRESS;
        return new int[] {
            command(GeCommands.TRXSBP, source & 0x00FFFFFF),
            command(GeCommands.TRXSBW, 0x00080000 | stridePixels),
            command(GeCommands.TRXDBP, destination & 0x00FFFFFF),
            command(GeCommands.TRXDBW, 0x00040000 | stridePixels),
            command(GeCommands.TRXSIZE, 0x401),
            command(GeCommands.TRXKICK, GeCommands.TRXKICK_32BIT_TEXEL_SIZE),
            command(GeCommands.FINISH, 0),
            command(GeCommands.END, 0)
        };
    }

    private static int[] texturedSpritePacket() {
        List<Integer> words = new ArrayList<Integer>();
        words.add(command(GeCommands.BASE, 0x00080000));
        words.add(command(GeCommands.FBP, FRAMEBUFFER_ADDRESS & 0x00FFFFFF));
        words.add(command(GeCommands.FBW, FRAMEBUFFER_WIDTH));
        words.add(command(GeCommands.PSM, GeCommands.TPSM_PIXEL_STORAGE_MODE_32BIT_ABGR8888));
        words.add(command(GeCommands.SCISSOR1, 0));
        words.add(command(GeCommands.SCISSOR2, 31 | (31 << 10)));
        words.add(command(GeCommands.XSCALE, floatArgument(1.0f)));
        words.add(command(GeCommands.YSCALE, floatArgument(1.0f)));
        words.add(command(GeCommands.XPOS, floatArgument(0.0f)));
        words.add(command(GeCommands.YPOS, floatArgument(0.0f)));
        words.add(command(GeCommands.TME, 1));
        words.add(command(GeCommands.TBP0, TEXTURE_ADDRESS & 0x00FFFFFF));
        words.add(command(GeCommands.TBW0, ((TEXTURE_ADDRESS >>> 8) & 0x000F0000) | TEXTURE_STRIDE_WORDS));
        words.add(command(GeCommands.TSIZE0, 3 | (3 << 8)));
        words.add(command(GeCommands.TMAP,
                GeCommands.TMAP_TEXTURE_MAP_MODE_TEXTURE_COORDINATES_UV |
                        (GeCommands.TMAP_TEXTURE_PROJECTION_MODE_TEXTURE_COORDINATES << 8)));
        words.add(command(GeCommands.TMODE, 0));
        words.add(command(GeCommands.TPSM, GeCommands.TPSM_PIXEL_STORAGE_MODE_32BIT_ABGR8888));
        words.add(command(GeCommands.TFLT, GeCommands.TFLT_NEAREST));
        words.add(command(GeCommands.TWRAP, 1 | (1 << 8)));
        words.add(command(GeCommands.TFUNC,
                GeCommands.TFUNC_FRAGMENT_DOUBLE_TEXTURE_EFECT_REPLACE |
                        (GeCommands.TFUNC_FRAGMENT_DOUBLE_TEXTURE_COLOR_ALPHA_IS_READ << 8)));
        int vertexType = (1 << 23) | (3 << 7) | (7 << 2) | 3;
        words.add(command(GeCommands.VTYPE, vertexType));
        words.add(command(GeCommands.VADDR, VERTEX_ADDRESS & 0x00FFFFFF));
        words.add(command(GeCommands.PRIM, (GeCommands.PRIM_SPRITES << 16) | 2));
        words.add(command(GeCommands.FINISH, 0));
        words.add(command(GeCommands.END, 0));

        int[] packet = new int[words.size()];
        for (int i = 0; i < packet.length; i++) packet[i] = words.get(i);
        return packet;
    }

    private static FixtureResult execute(String name) throws Exception {
        FixtureResult result = new FixtureResult();
        result.name = name;

        GEProfiler.initialise();
        if (GEProfiler.isProfilerEnabled()) {
            throw new IllegalStateException("The private fixture settings must set emu.profiler=false");
        }
        setEmulatorClock();

        Memory memory = Memory.getInstance();
        VideoEngine video = VideoEngine.getInstance();
        ObservedSoftwareRenderer software = new ObservedSoftwareRenderer();
        GeContext context = video.getContext();
        software.setGeContext(context);
        setPrivateField(video, "re", software);
        Modules.sceDisplayModule.setRenderingEngine(software);
        // Avoid sceDisplay's GUI display thread while selecting its software-only GE path.
        setPrivateField(Modules.sceDisplayModule, "useSoftwareRenderer", Boolean.TRUE);
        software.startDisplay();

        int[] packet;
        if ("sprite".equals(name) || "clear-sprite".equals(name)) {
            packet = spritePacket("clear-sprite".equals(name));
            memory.memset(FRAMEBUFFER_ADDRESS, (byte) 0xA5,
                    REGION_HEIGHT * FRAMEBUFFER_WIDTH * 4);
            int[] vertices = {
                0xFF0000FF, Float.floatToRawIntBits(2.0f), Float.floatToRawIntBits(2.0f), Float.floatToRawIntBits(0.0f),
                0xFF0000FF, Float.floatToRawIntBits(8.0f), Float.floatToRawIntBits(8.0f), Float.floatToRawIntBits(0.0f)
            };
            for (int i = 0; i < vertices.length; i++) {
                memory.write32(VERTEX_ADDRESS + i * 4, vertices[i]);
            }
        } else if ("textured-sprite".equals(name)) {
            result.fixtureClass = "sdk-contract-valid";
            packet = texturedSpritePacket();
            memory.memset(FRAMEBUFFER_ADDRESS, (byte) 0xA5,
                    (REGION_HEIGHT + FRAMEBUFFER_GUARD_ROWS) * FRAMEBUFFER_WIDTH * 4);
            for (int i = 0; i < TEXTURE_STORAGE_WORDS; i++) {
                memory.write32(TEXTURE_STORAGE_BASE + i * 4, SENTINEL);
            }
            for (int y = 0; y < TEXTURE_HEIGHT; y++) {
                for (int x = 0; x < TEXTURE_WIDTH; x++) {
                    int offset = TEXTURE_GUARD_WORDS + y * TEXTURE_STRIDE_WORDS + x;
                    memory.write32(TEXTURE_STORAGE_BASE + offset * 4, texturePixel(x, y));
                }
            }
            int[] vertices = {
                Float.floatToRawIntBits(0.5f), Float.floatToRawIntBits(0.5f), 0xFFFFFFFF,
                Float.floatToRawIntBits(2.0f), Float.floatToRawIntBits(2.0f), Float.floatToRawIntBits(0.0f),
                Float.floatToRawIntBits(6.5f), Float.floatToRawIntBits(6.5f), 0xFFFFFFFF,
                Float.floatToRawIntBits(8.0f), Float.floatToRawIntBits(8.0f), Float.floatToRawIntBits(0.0f),
            };
            for (int i = 0; i < vertices.length; i++) {
                memory.write32(VERTEX_ADDRESS + i * 4, vertices[i]);
            }
        } else if ("transfer".equals(name) || "transfer-stride16".equals(name)) {
            boolean alignedTransfer = "transfer-stride16".equals(name);
            int stridePixels = alignedTransfer ? 16 : 2;
            int storageWords = alignedTransfer ? stridePixels * 2 : TRANSFER_PIXELS.length;
            result.fixtureClass = alignedTransfer ? "sdk-contract-valid" : "unsupported-differential-only";
            result.transferStridePixels = stridePixels;
            packet = transferPacket(stridePixels);
            result.sourceWords = TRANSFER_PIXELS.clone();
            result.destinationWords = new int[storageWords];
            memory.memset(FRAMEBUFFER_ADDRESS, (byte) 0xA5, storageWords * 4);
            int source = 0x08801000;
            for (int i = 0; i < storageWords; i++) {
                memory.write32(source + i * 4, alignedTransfer ? SOURCE_GUARD : SENTINEL);
            }
            int[] activeOffsets = alignedTransfer ? new int[] { 0, 1, 16, 17 } : new int[] { 0, 1, 2, 3 };
            for (int i = 0; i < activeOffsets.length; i++) {
                memory.write32(source + activeOffsets[i] * 4, result.sourceWords[i]);
            }
        } else {
            throw new IllegalArgumentException("Unknown fixture case: " + name);
        }

        result.packet = packet;
        for (int i = 0; i < packet.length; i++) {
            memory.write32(LIST_ADDRESS + i * 4, packet[i]);
        }

        ObservedGeList list = new ObservedGeList(1, LIST_ADDRESS);
        list.init(LIST_ADDRESS, 0, -1, null);
        video.pushDrawList(list);
        video.update();
        RendererExecutor.getInstance().waitForRenderingCompletion();

        result.listStatus = list.status;
        result.endPc = list.getPc();
        result.listDone = list.isDone();
        result.listFinished = list.isFinished();
        result.listEnded = list.isEnded();
        result.finishCallbackAttempted = list.finishCallbackAttempted;
        result.syncCallbackAttempted = list.syncCallbackAttempted;
        result.clearModeAtDraw = software.clearModeAtDraw;
        result.drawArraysCalls = software.drawArraysCalls;
        result.commands.addAll(list.commands);

        if ("textured-sprite".equals(name)) {
            result.framebufferGuardsPreserved = true;
            for (int y = 0; y < REGION_HEIGHT + FRAMEBUFFER_GUARD_ROWS; y++) {
                int firstGuardX = y < REGION_HEIGHT ? REGION_WIDTH : 0;
                for (int x = firstGuardX; x < FRAMEBUFFER_WIDTH; x++) {
                    if (memory.read32(FRAMEBUFFER_ADDRESS + (y * FRAMEBUFFER_WIDTH + x) * 4) != SENTINEL) {
                        result.framebufferGuardsPreserved = false;
                    }
                }
            }
            result.textureContentsPreserved = true;
            result.texturePaddingGuardsPreserved = true;
            result.textureBoundaryGuardsPreserved = true;
            result.textureStorageWords = new int[TEXTURE_STORAGE_WORDS];
            for (int i = 0; i < TEXTURE_STORAGE_WORDS; i++) {
                int observed = memory.read32(TEXTURE_STORAGE_BASE + i * 4);
                int expected = expectedTextureStorageWord(i);
                result.textureStorageWords[i] = observed;
                if (observed != expected) result.textureContentsPreserved = false;
                int texel = i - TEXTURE_GUARD_WORDS;
                int row = texel >= 0 ? texel / TEXTURE_STRIDE_WORDS : -1;
                int column = texel >= 0 ? texel % TEXTURE_STRIDE_WORDS : -1;
                boolean padding = i < TEXTURE_GUARD_WORDS || row >= TEXTURE_HEIGHT ||
                        (row >= 0 && column >= TEXTURE_WIDTH);
                if (padding && observed != SENTINEL) result.texturePaddingGuardsPreserved = false;
                if ((i < TEXTURE_GUARD_WORDS || i >= TEXTURE_GUARD_WORDS + TEXTURE_STRIDE_WORDS * TEXTURE_HEIGHT) &&
                        observed != SENTINEL) result.textureBoundaryGuardsPreserved = false;
            }
        }

        if ("transfer".equals(name) || "transfer-stride16".equals(name)) {
            boolean alignedTransfer = "transfer-stride16".equals(name);
            int[] activeOffsets = alignedTransfer ? new int[] { 0, 1, 16, 17 } : new int[] { 0, 1, 2, 3 };
            result.guardWordsPreserved = true;
            result.sourceGuardWordsPreserved = true;
            for (int i = 0; i < result.destinationWords.length; i++) {
                result.destinationWords[i] = memory.read32(FRAMEBUFFER_ADDRESS + i * 4);
                if (result.destinationWords[i] != SENTINEL) {
                    result.changedPixels++;
                }
                boolean active = false;
                for (int activeOffset : activeOffsets) active |= i == activeOffset;
                if (!active && result.destinationWords[i] != SENTINEL) result.guardWordsPreserved = false;
                if (alignedTransfer && !active && memory.read32(0x08801000 + i * 4) != SOURCE_GUARD) {
                    result.sourceGuardWordsPreserved = false;
                }
            }
        } else {
            byte[] region = new byte[REGION_WIDTH * REGION_HEIGHT * 4];
            ByteBuffer regionWords = ByteBuffer.wrap(region).order(ByteOrder.LITTLE_ENDIAN);
            for (int y = 0; y < REGION_HEIGHT; y++) {
                for (int x = 0; x < REGION_WIDTH; x++) {
                    int address = FRAMEBUFFER_ADDRESS + (y * FRAMEBUFFER_WIDTH + x) * 4;
                    int pixel = memory.read32(address);
                    regionWords.putInt((y * REGION_WIDTH + x) * 4, pixel);
                    if (pixel != SENTINEL) {
                        result.changedPixels++;
                        result.changedSamples.add(String.format("%d,%d:%08X", x, y, pixel));
                    }
                }
            }
            result.framebufferSha256 = sha256(region);
        }

        if (result.commands.size() != packet.length) {
            throw new IllegalStateException("Observed command count differs from the synthetic packet: " + result.commands.size() + " != " + packet.length);
        }
        for (int i = 0; i < packet.length; i++) {
            if (result.commands.get(i).word != packet[i]) {
                throw new IllegalStateException("Observed command order differs at index " + i);
            }
        }
        if (!result.listDone || !result.listFinished || !result.listEnded) {
            throw new IllegalStateException("The original JPCSP list executor did not reach DONE/FINISH/END");
        }
        if (!result.finishCallbackAttempted || !result.syncCallbackAttempted) {
            throw new IllegalStateException("Expected list callback boundaries were not observed");
        }
        if ("sprite".equals(name) && (result.drawArraysCalls != 1 || result.changedPixels != 36 || result.clearModeAtDraw)) {
            throw new IllegalStateException("The sprite fixture did not write the expected 6x6 ordinary draw region");
        }
        if ("clear-sprite".equals(name) && (result.drawArraysCalls != 1 || result.changedPixels != 36 || !result.clearModeAtDraw)) {
            throw new IllegalStateException("The clear-mode fixture did not execute its 6x6 draw while CLEAR mode was active");
        }
        if ("textured-sprite".equals(name)) {
            Set<String> sampledColors = new HashSet<String>();
            for (String sample : result.changedSamples) sampledColors.add(sample.substring(sample.indexOf(':') + 1));
            if (result.drawArraysCalls != 1 || result.changedPixels != 36 || result.clearModeAtDraw ||
                    sampledColors.size() < 4 || !result.framebufferGuardsPreserved ||
                    !result.textureContentsPreserved || !result.texturePaddingGuardsPreserved ||
                    !result.textureBoundaryGuardsPreserved) {
                throw new IllegalStateException("The texture sprite did not consume varied texels while preserving VRAM/texture guards");
            }
        }
        if ("transfer".equals(name) || "transfer-stride16".equals(name)) {
            int[] activeOffsets = "transfer-stride16".equals(name)
                ? new int[] { 0, 1, 16, 17 } : new int[] { 0, 1, 2, 3 };
            for (int i = 0; i < activeOffsets.length; i++) {
                if (result.destinationWords[activeOffsets[i]] != result.sourceWords[i]) {
                    throw new IllegalStateException("TRXKICK transfer did not preserve the active synthetic source words");
                }
            }
            if (!result.guardWordsPreserved || !result.sourceGuardWordsPreserved ||
                    result.changedPixels != result.sourceWords.length) {
                throw new IllegalStateException("TRXKICK transfer changed a row-padding guard or omitted an active pixel");
            }
        }
        return result;
    }

    private static String sha256(byte[] input) throws Exception {
        byte[] digest = MessageDigest.getInstance("SHA-256").digest(input);
        StringBuilder value = new StringBuilder();
        for (byte item : digest) {
            value.append(String.format("%02x", item & 0xFF));
        }
        return value.toString();
    }

    private static String quote(String value) {
        StringBuilder result = new StringBuilder("\"");
        for (int i = 0; i < value.length(); i++) {
            char c = value.charAt(i);
            if (c == '\\' || c == '\"') {
                result.append('\\').append(c);
            } else if (c == '\n') {
                result.append("\\n");
            } else if (c == '\r') {
                result.append("\\r");
            } else if (c == '\t') {
                result.append("\\t");
            } else {
                result.append(c);
            }
        }
        result.append('\"');
        return result.toString();
    }

    private static String hex32(int value) {
        return String.format("0x%08X", value);
    }

    private static String json(FixtureResult result, VideoEngine video) {
        StringBuilder output = new StringBuilder();
        output.append("{\"schema\":\"recorded-ge-case-v1\"");
        output.append(",\"case\":").append(quote(result.name));
        output.append(",\"reference_revision\":").append(quote(SOURCE_REVISION));
        output.append(",\"reference_runtime_jar_sha256\":").append(quote(JAR_SHA256));
        output.append(",\"backend\":").append(quote(RESoftware.class.getName()));
        output.append(",\"observer_backend_class\":").append(quote(video.getRenderingEngine().getClass().getName()));
        output.append(",\"software_only\":true,\"firmware_booted\":false,\"gpu_context_requested\":false");
        output.append(",\"list_status\":").append(result.listStatus);
        output.append(",\"list_done\":").append(result.listDone);
        output.append(",\"list_finished\":").append(result.listFinished);
        output.append(",\"list_ended\":").append(result.listEnded);
        output.append(",\"finish_callback_attempted\":").append(result.finishCallbackAttempted);
        output.append(",\"sync_callback_attempted\":").append(result.syncCallbackAttempted);
        output.append(",\"callbacks_suppressed\":true");
        output.append(",\"end_pc\":").append(quote(hex32(result.endPc)));
        output.append(",\"commands\":[");
        for (int i = 0; i < result.commands.size(); i++) {
            CommandEvent event = result.commands.get(i);
            if (i != 0) output.append(',');
            output.append("{\"pc\":").append(quote(hex32(event.address)));
            output.append(",\"word\":").append(quote(hex32(event.word)));
            output.append(",\"name\":").append(quote(video.commandToString(VideoEngine.command(event.word))));
            output.append('}');
        }
        output.append(']');
        output.append(",\"draw_arrays_calls\":").append(result.drawArraysCalls);
        output.append(",\"clear_mode_at_draw\":").append(result.clearModeAtDraw);
        if ("textured-sprite".equals(result.name)) {
            output.append(",\"framebuffer_guards_preserved\":").append(result.framebufferGuardsPreserved);
            output.append(",\"texture\":{\"address\":").append(quote(hex32(TEXTURE_ADDRESS)));
            output.append(",\"width\":").append(TEXTURE_WIDTH);
            output.append(",\"height\":").append(TEXTURE_HEIGHT);
            output.append(",\"stride_words\":").append(TEXTURE_STRIDE_WORDS);
            output.append(",\"format_code\":3,\"format\":\"ABGR8888\",\"swizzled\":false");
            output.append(",\"min_filter\":\"nearest\",\"mag_filter\":\"nearest\",\"function\":\"replace_rgba\"");
            output.append(",\"contents_preserved\":").append(result.textureContentsPreserved);
            output.append(",\"padding_guards_preserved\":").append(result.texturePaddingGuardsPreserved);
            output.append(",\"boundary_guards_preserved\":").append(result.textureBoundaryGuardsPreserved);
            output.append(",\"storage_words\":[");
            for (int i = 0; i < result.textureStorageWords.length; i++) {
                if (i != 0) output.append(',');
                output.append(quote(hex32(result.textureStorageWords[i])));
            }
            output.append("]}");
        }
        if (result.fixtureClass != null) {
            output.append(",\"fixture_class\":").append(quote(result.fixtureClass));
            if (result.sourceWords != null) {
                output.append(",\"transfer_stride_pixels\":").append(result.transferStridePixels);
                output.append(",\"guard_words_preserved\":").append(result.guardWordsPreserved);
                output.append(",\"source_guard_words_preserved\":").append(result.sourceGuardWordsPreserved);
            }
        }
        output.append(",\"target\":{\"framebuffer\":").append(quote(hex32(FRAMEBUFFER_ADDRESS)));
        output.append(",\"stride_pixels\":").append(FRAMEBUFFER_WIDTH);
        output.append(",\"format\":\"ABGR8888\"}");
        output.append(",\"changed_pixels\":").append(result.changedPixels);
        if (result.framebufferSha256 != null) {
            output.append(",\"region_sha256\":").append(quote(result.framebufferSha256));
            output.append(",\"changed_samples\":[");
            for (int i = 0; i < result.changedSamples.size(); i++) {
                if (i != 0) output.append(',');
                output.append(quote(result.changedSamples.get(i)));
            }
            output.append(']');
        }
        if (result.sourceWords != null) {
            output.append(",\"source_words\":[");
            for (int i = 0; i < result.sourceWords.length; i++) {
                if (i != 0) output.append(',');
                output.append(quote(hex32(result.sourceWords[i])));
            }
            output.append(']');
            output.append(",\"destination_words\":[");
            for (int i = 0; i < result.destinationWords.length; i++) {
                if (i != 0) output.append(',');
                output.append(quote(hex32(result.destinationWords[i])));
            }
            output.append(']');
        }
        output.append(",\"passed\":true}");
        return output.toString();
    }

    public static void main(String[] arguments) {
        try {
            if (arguments.length != 1) {
                throw new IllegalArgumentException("Expected one fixture case: sprite, clear-sprite, transfer, transfer-stride16, or textured-sprite");
            }
            FixtureResult result = execute(arguments[0]);
            System.out.println(json(result, VideoEngine.getInstance()));
        } catch (Throwable error) {
            error.printStackTrace(System.err);
            System.exit(2);
        } finally {
            RendererExecutor.exit();
        }
    }
}
