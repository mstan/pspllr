/* SPDX-License-Identifier: GPL-3.0-only
 * JPCSP software-GE adapter for the GoW CPU-write RTT packet pair.
 * Packet words, vertices, sentinels, and CPU texel formula mirror the synthetic
 * fixture in tools/gow_native/gpu_contract.c; this Java adapter is authored here.
 * It copies no donor runtime or JPCSP implementation, firmware, or game assets.
 */
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.ArrayList;
import java.util.List;

import jpcsp.Clock;
import jpcsp.Emulator;
import jpcsp.Memory;
import jpcsp.HLE.Modules;
import jpcsp.HLE.kernel.types.PspGeList;
import jpcsp.graphics.GEProfiler;
import jpcsp.graphics.RE.software.RESoftware;
import jpcsp.graphics.RE.software.RendererExecutor;
import jpcsp.graphics.VideoEngine;

public final class GeRttPartialPreserveFixture {
    private static final int VRAM_LOW = 0x04000000;
    private static final int VRAM_HIGH = 0x04200000;
    private static final int TARGET_BYTES = 512 * 512 * 4;
    private static final int SOURCE = VRAM_LOW;
    private static final int DESTINATION = VRAM_LOW + TARGET_BYTES;
    private static final int STRIDE_WORDS = 512;
    private static final int SENTINEL_SOURCE = 0xA5A5A5A5;
    private static final int SENTINEL_DESTINATION = 0x5A5A5A5A;
    private static final int PIXEL_WIDTH = 8;
    private static final int PIXEL_HEIGHT = 8;
    private static final int CPU_WRITE_WIDTH = 4;
    private static final int CPU_WRITE_HEIGHT = 4;
    private static final int SOURCE_VERTEX_WORDS = 8;
    private static final int TEXTURED_VERTEX_WORDS = 12;

    private static final class CommandEvent {
        final int address;
        final int word;

        CommandEvent(int address, int word) {
            this.address = address;
            this.word = word;
        }
    }

    private static final class ObservedGeList extends PspGeList {
        final List<CommandEvent> commands = new ArrayList<CommandEvent>();
        private int logicalAddress;
        boolean finishCallbackAttempted;
        boolean syncCallbackAttempted;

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
        volatile int drawArraysCalls;

        @Override
        public void drawArrays(int primitive, int first, int count) {
            drawArraysCalls++;
            super.drawArrays(primitive, first, count);
        }
    }

    private static final class ListObservation {
        final int address;
        final int drawCalls;
        final ObservedGeList list;

        ListObservation(int address, int drawCalls, ObservedGeList list) {
            this.address = address;
            this.drawCalls = drawCalls;
            this.list = list;
        }
    }

    private static int command(int opcode, int argument) {
        return (opcode << 24) | (argument & 0x00FFFFFF);
    }

    private static int floatArgument(float value) {
        return (Float.floatToRawIntBits(value) >>> 8) & 0x00FFFFFF;
    }

    private static int cpuTexel(int x, int y) {
        return 0xFF000000 | ((x * 23 + y * 7) << 16) |
                ((y * 29 + 3) << 8) | (x * 31 + 5);
    }

    private static int[] sourcePacket(int vertexAddress) {
        int base = (vertexAddress >>> 8) & 0x000F0000;
        return new int[] {
            command(0x10, base),
            command(0x9C, SOURCE & 0x00FFFFFF),
            command(0x9D, STRIDE_WORDS),
            command(0x9E, 3),
            command(0xD2, 3),
            command(0xD4, 0),
            command(0xD5, 31 | (31 << 10)),
            command(0x42, floatArgument(1.0f)),
            command(0x43, floatArgument(1.0f)),
            command(0x45, floatArgument(0.0f)),
            command(0x46, floatArgument(0.0f)),
            command(0x12, (1 << 23) | (3 << 7) | (7 << 2)),
            command(0x01, vertexAddress & 0x00FFFFFF),
            command(0x04, (6 << 16) | 2),
            command(0x0F, 0),
            command(0x0C, 0)
        };
    }

    private static int[] targetTexturePacket(int vertexAddress) {
        int base = (vertexAddress >>> 8) & 0x000F0000;
        int textureWidth = ((SOURCE >>> 8) & 0x000F0000) | STRIDE_WORDS;
        int vertexType = (1 << 23) | (3 << 7) | (7 << 2) | 3;
        return new int[] {
            command(0x10, base),
            command(0x9C, DESTINATION & 0x00FFFFFF),
            command(0x9D, STRIDE_WORDS),
            command(0x9E, 3),
            command(0xD2, 3),
            command(0xD4, 0),
            command(0xD5, 31 | (31 << 10)),
            command(0x42, floatArgument(1.0f)),
            command(0x43, floatArgument(1.0f)),
            command(0x45, floatArgument(0.0f)),
            command(0x46, floatArgument(0.0f)),
            command(0x1E, 1),
            command(0xA0, SOURCE & 0x00FFFFFF),
            command(0xA8, textureWidth),
            command(0xB8, 3 | (3 << 8)),
            command(0xC0, 1 << 8),
            command(0xC2, 0),
            command(0xC3, 3),
            command(0xC6, 0),
            command(0xC7, 1 | (1 << 8)),
            command(0xC9, 3 | (1 << 8)),
            command(0x12, vertexType),
            command(0x01, vertexAddress & 0x00FFFFFF),
            command(0x04, (6 << 16) | 2),
            command(0x0F, 0),
            command(0x0C, 0)
        };
    }

    private static void writeWords(Memory memory, int address, int[] words) {
        for (int i = 0; i < words.length; i++) memory.write32(address + i * 4, words[i]);
    }

    private static void validateRamRange(int address, int bytes, String name) {
        long end = (address & 0xFFFFFFFFL) + bytes;
        if ((address & 3) != 0 || address < 0x08000000 || end > 0x0A000000L) {
            throw new IllegalArgumentException(name + " must be an aligned PSP RAM span");
        }
    }

    private static void validateAddressSet(int sourceList, int targetList, int sourceVertices,
                                           int targetVertices, int sourceListBytes,
                                           int targetListBytes) {
        validateRamRange(sourceList, sourceListBytes, "source list");
        validateRamRange(targetList, targetListBytes, "target list");
        validateRamRange(sourceVertices, SOURCE_VERTEX_WORDS * 4, "source vertices");
        validateRamRange(targetVertices, TEXTURED_VERTEX_WORDS * 4, "target vertices");
        long[][] spans = {
            { sourceList & 0xFFFFFFFFL, (sourceList & 0xFFFFFFFFL) + sourceListBytes },
            { targetList & 0xFFFFFFFFL, (targetList & 0xFFFFFFFFL) + targetListBytes },
            { sourceVertices & 0xFFFFFFFFL, (sourceVertices & 0xFFFFFFFFL) + SOURCE_VERTEX_WORDS * 4 },
            { targetVertices & 0xFFFFFFFFL, (targetVertices & 0xFFFFFFFFL) + TEXTURED_VERTEX_WORDS * 4 }
        };
        for (int i = 0; i < spans.length; i++) {
            for (int j = i + 1; j < spans.length; j++) {
                if (spans[i][0] < spans[j][1] && spans[j][0] < spans[i][1]) {
                    throw new IllegalArgumentException("GE command and vertex spans overlap");
                }
            }
        }
        int[] addresses = { sourceList, targetList, sourceVertices, targetVertices };
        for (int i = 0; i < addresses.length; i++) {
            for (int j = i + 1; j < addresses.length; j++) {
                if ((addresses[i] & 0x0F000000) != 0x08000000 ||
                        (addresses[j] & 0x0F000000) != 0x08000000) {
                    throw new IllegalArgumentException("Fixture allocations must resolve in PSP user RAM");
                }
            }
        }
    }

    private static void setPrivateField(Object target, String name, Object value) throws Exception {
        java.lang.reflect.Field field = target.getClass().getDeclaredField(name);
        field.setAccessible(true);
        field.set(target, value);
    }

    private static void setEmulatorClock() throws Exception {
        java.lang.reflect.Field field = Emulator.class.getDeclaredField("clock");
        field.setAccessible(true);
        field.set(null, new Clock());
    }

    private static ListObservation executeList(VideoEngine video, ObservedSoftwareRenderer renderer,
                                               int id, int address) throws Exception {
        ObservedGeList list = new ObservedGeList(id, address);
        list.init(address, 0, -1, null);
        int drawsBefore = renderer.drawArraysCalls;
        video.pushDrawList(list);
        video.update();
        RendererExecutor.getInstance().waitForRenderingCompletion();
        return new ListObservation(address, renderer.drawArraysCalls - drawsBefore, list);
    }

    private static byte[] snapshot(Memory memory, int address) {
        ByteBuffer bytes = ByteBuffer.allocate(TARGET_BYTES).order(ByteOrder.LITTLE_ENDIAN);
        for (int offset = 0; offset < TARGET_BYTES; offset += 4) {
            bytes.putInt(offset, memory.read32(address + offset));
        }
        return bytes.array();
    }

    private static void writeFile(Path path, byte[] bytes) throws IOException {
        Files.write(path, bytes);
    }

    private static String hex32(int value) {
        return String.format("0x%08X", value);
    }

    private static String quote(String value) {
        return "\"" + value.replace("\\", "\\\\").replace("\"", "\\\"") + "\"";
    }

    private static String listJson(ListObservation observation) {
        ObservedGeList list = observation.list;
        StringBuilder json = new StringBuilder();
        json.append("{\"list_address\":").append(quote(hex32(observation.address)));
        json.append(",\"status\":").append(list.status);
        json.append(",\"pc\":").append(quote(hex32(list.getPc())));
        json.append(",\"done\":").append(list.isDone());
        json.append(",\"finished\":").append(list.isFinished());
        json.append(",\"ended\":").append(list.isEnded());
        json.append(",\"finish_callback_attempted\":").append(list.finishCallbackAttempted);
        json.append(",\"sync_callback_attempted\":").append(list.syncCallbackAttempted);
        json.append(",\"draw_arrays_calls\":").append(observation.drawCalls);
        json.append(",\"commands\":[");
        for (int i = 0; i < list.commands.size(); i++) {
            if (i != 0) json.append(',');
            CommandEvent event = list.commands.get(i);
            json.append("{\"address\":").append(quote(hex32(event.address)));
            json.append(",\"word\":").append(quote(hex32(event.word))).append('}');
        }
        json.append("]}");
        return json.toString();
    }

    private static boolean exactCpuPixels(Memory memory) {
        for (int y = 0; y < CPU_WRITE_HEIGHT; y++) {
            for (int x = 0; x < CPU_WRITE_WIDTH; x++) {
                if (memory.read32(SOURCE + (y * STRIDE_WORDS + x) * 4) != cpuTexel(x, y)) return false;
            }
        }
        return true;
    }

    private static boolean sourceGuardPreserved(Memory memory) {
        for (int y = 0; y < 512; y++) {
            for (int x = 0; x < STRIDE_WORDS; x++) {
                boolean cpuPatch = x < CPU_WRITE_WIDTH && y < CPU_WRITE_HEIGHT;
                boolean firstDraw = x >= 2 && x < 8 && y >= 2 && y < 8;
                if (cpuPatch || firstDraw) continue;
                if (memory.read32(SOURCE + (y * STRIDE_WORDS + x) * 4) != SENTINEL_SOURCE) return false;
            }
        }
        return true;
    }

    private static boolean destinationGuardPreserved(Memory memory) {
        for (int y = 0; y < 512; y++) {
            for (int x = 0; x < STRIDE_WORDS; x++) {
                boolean targetDraw = x >= 2 && x < 8 && y >= 2 && y < 8;
                if (targetDraw) continue;
                if (memory.read32(DESTINATION + (y * STRIDE_WORDS + x) * 4) != SENTINEL_DESTINATION) return false;
            }
        }
        return true;
    }

    private static int expectedDestinationPixel(int x, int y) {
        if (x >= 2 && x < 8 && y >= 2 && y < 8) {
            /* The nearest texel is (x-1,y-1). CPU-covered texels win; untouched first-draw
             * blue pixels and original target background remain visible elsewhere. */
            int sourceX = x - 1;
            int sourceY = y - 1;
            if (sourceX < CPU_WRITE_WIDTH && sourceY < CPU_WRITE_HEIGHT) {
                return (SENTINEL_DESTINATION & 0xFF000000) | (cpuTexel(sourceX, sourceY) & 0x00FFFFFF);
            }
            if (sourceX >= 2 && sourceX < 8 && sourceY >= 2 && sourceY < 8) {
                return (SENTINEL_DESTINATION & 0xFF000000) | 0x000000FF;
            }
            return (SENTINEL_DESTINATION & 0xFF000000) | (SENTINEL_SOURCE & 0x00FFFFFF);
        }
        return SENTINEL_DESTINATION;
    }

    private static int retainedFirstDrawColors(Memory memory) {
        int count = 0;
        for (int y = 2; y < 8; y++) {
            for (int x = 2; x < 8; x++) {
                if (x < CPU_WRITE_WIDTH && y < CPU_WRITE_HEIGHT) continue;
                if (memory.read32(SOURCE + (y * STRIDE_WORDS + x) * 4) != 0xA50000FF) return -1;
                count++;
            }
        }
        return count;
    }

    private static boolean destinationPatternExact(Memory memory) {
        for (int y = 0; y < PIXEL_HEIGHT; y++) {
            for (int x = 0; x < PIXEL_WIDTH; x++) {
                int actual = memory.read32(DESTINATION + (y * STRIDE_WORDS + x) * 4);
                if (actual != expectedDestinationPixel(x, y)) return false;
            }
        }
        return true;
    }

    private static boolean exactCommands(ListObservation observation, int[] expectedPacket) {
        if (observation.list.commands.size() != expectedPacket.length) return false;
        for (int i = 0; i < expectedPacket.length; i++) {
            CommandEvent event = observation.list.commands.get(i);
            if (event.address != observation.address + i * 4 || event.word != expectedPacket[i]) return false;
        }
        return true;
    }

    private static boolean spansValid() {
        return SOURCE >= VRAM_LOW && SOURCE + TARGET_BYTES <= DESTINATION &&
                DESTINATION + TARGET_BYTES <= VRAM_HIGH;
    }

    private static boolean spanEquals(Memory memory, int address, int expected) {
        for (int offset = 0; offset < TARGET_BYTES; offset += 4) {
            if (memory.read32(address + offset) != expected) return false;
        }
        return true;
    }

    private static String observationsJson(int sourceListAddress, int targetListAddress,
                                          int sourceVerticesAddress, int targetVerticesAddress,
                                          int[] sourcePacket, int[] targetPacket,
                                          ListObservation sourceList, ListObservation targetList,
                                          boolean sourceCommandsExact, boolean targetCommandsExact,
                                          boolean cpuPixelsExact, boolean cpuPixelsAfterSecondExact, boolean sourceGuards,
                                          boolean destinationGuards, boolean destinationPatternExact,
                                          int changedInsideTarget, int preservedFirstDrawColorPixels,
                                          boolean initialSourceSentinel, boolean initialDestinationSentinel,
                                          String sourceBeforeFile, String sourceTextureFile,
                                          String destinationFile, String initialSourceFile,
                                          String initialDestinationFile) {
        StringBuilder json = new StringBuilder();
        json.append("{\"schema\":\"jpcsp-ge-rtt-partial-preserve-software-observation-v1\"");
        json.append(",\"case\":\"cpu-write-rtt-partial-preserve\"");
        json.append(",\"status\":\"observed\",\"passed\":true");
        json.append(",\"qualification\":\"software-reference-only\"");
        json.append(",\"vram\":{\"base\":").append(quote(hex32(VRAM_LOW)));
        json.append(",\"end\":").append(quote(hex32(VRAM_HIGH)));
        json.append(",\"source\":").append(quote(hex32(SOURCE)));
        json.append(",\"destination\":").append(quote(hex32(DESTINATION)));
        json.append(",\"span_bytes_each\":").append(TARGET_BYTES);
        json.append(",\"non_overlapping\":").append(spansValid()).append('}');
        json.append(",\"input_addresses\":{\"source_list\":").append(quote(hex32(sourceListAddress)));
        json.append(",\"target_list\":").append(quote(hex32(targetListAddress)));
        json.append(",\"source_vertices\":").append(quote(hex32(sourceVerticesAddress)));
        json.append(",\"target_vertices\":").append(quote(hex32(targetVerticesAddress))).append('}');
        json.append(",\"lists\":[").append(listJson(sourceList)).append(',').append(listJson(targetList)).append(']');
        json.append(",\"packet_words\":{\"source\":[");
        appendWords(json, sourcePacket);
        json.append("],\"target\":[");
        appendWords(json, targetPacket);
        json.append("]}");
        json.append(",\"commands_exact\":{\"source\":").append(sourceCommandsExact);
        json.append(",\"target\":").append(targetCommandsExact).append('}');
        json.append(",\"cpu_write\":{\"between_completed_lists\":true");
        json.append(",\"width\":4,\"height\":4,\"stride_words\":512");
        json.append(",\"formula\":\"0xFF000000|((x*23+y*7)<<16)|((y*29+3)<<8)|(x*31+5)\"");
        json.append(",\"all_16_exact_before_second_list\":").append(cpuPixelsExact);
        json.append(",\"all_16_exact_after_second_list\":").append(cpuPixelsAfterSecondExact).append('}');
        json.append(",\"preserved_first_draw_color_pixels\":").append(preservedFirstDrawColorPixels);
        json.append(",\"guards\":{\"source_outside_cpu_and_first_draw\":").append(sourceGuards);
        json.append(",\"destination_outside_6x6_draw\":").append(destinationGuards);
        json.append(",\"destination_8x8_exact_nearest_pattern\":").append(destinationPatternExact);
        json.append(",\"non_sentinel_words_inside_destination_8x8\":").append(changedInsideTarget);
        json.append(",\"initial_source_full_span_sentinel\":").append(initialSourceSentinel);
        json.append(",\"initial_destination_full_span_sentinel\":").append(initialDestinationSentinel).append('}');
        json.append(",\"raw_spans\":{\"source_after_first_list_before_cpu\":").append(quote(sourceBeforeFile));
        json.append(",\"source_texture_after_cpu_and_second_list\":").append(quote(sourceTextureFile));
        json.append(",\"destination_after_second_list\":").append(quote(destinationFile));
        json.append(",\"source_initial_before_first_list\":").append(quote(initialSourceFile));
        json.append(",\"destination_initial_before_first_list\":").append(quote(initialDestinationFile)).append('}');
        json.append(",\"limitations\":[");
        json.append(quote("JPCSP RESoftware writes emulated VRAM directly; this is not PSP GPU cache-coherence evidence."));
        json.append(',').append(quote("The adapter performs the ordered Memory.write32 CPU update but cannot exercise donor rt_ge_cpu_wrote or hardware cache invalidation."));
        json.append(',').append(quote("Finish/sync callback bodies are suppressed; only their attempts and list completion status are observed."));
        json.append(',').append(quote("No firmware, kernel boot, game image, GPU context, device, or hardware is used."));
        json.append("]}");
        return json.toString();
    }

    private static void appendWords(StringBuilder json, int[] words) {
        for (int i = 0; i < words.length; i++) {
            if (i != 0) json.append(',');
            json.append(quote(hex32(words[i])));
        }
    }

    public static void main(String[] arguments) {
        try {
            if (arguments.length != 5) {
                throw new IllegalArgumentException("Expected source-list, target-list, source-vertices, target-vertices, output-directory");
            }
            int sourceListAddress = (int) Long.decode(arguments[0]).longValue();
            int targetListAddress = (int) Long.decode(arguments[1]).longValue();
            int sourceVerticesAddress = (int) Long.decode(arguments[2]).longValue();
            int targetVerticesAddress = (int) Long.decode(arguments[3]).longValue();
            Path output = Paths.get(arguments[4]);
            Files.createDirectories(output);

            int[] firstPacket = sourcePacket(sourceVerticesAddress);
            int[] secondPacket = targetTexturePacket(targetVerticesAddress);
            validateAddressSet(sourceListAddress, targetListAddress, sourceVerticesAddress,
                    targetVerticesAddress, firstPacket.length * 4, secondPacket.length * 4);
            if (!spansValid() || TARGET_BYTES != 1024 * 1024) {
                throw new IllegalStateException("RTT fixture VRAM spans are invalid");
            }

            GEProfiler.initialise();
            if (GEProfiler.isProfilerEnabled()) {
                throw new IllegalStateException("Private fixture Settings.properties must set emu.profiler=false");
            }
            setEmulatorClock();

            Memory memory = Memory.getInstance();
            VideoEngine video = VideoEngine.getInstance();
            ObservedSoftwareRenderer software = new ObservedSoftwareRenderer();
            software.setGeContext(video.getContext());
            setPrivateField(video, "re", software);
            Modules.sceDisplayModule.setRenderingEngine(software);
            setPrivateField(Modules.sceDisplayModule, "useSoftwareRenderer", Boolean.TRUE);
            software.startDisplay();

            memory.memset(SOURCE, (byte) 0xA5, TARGET_BYTES);
            memory.memset(DESTINATION, (byte) 0x5A, TARGET_BYTES);
            boolean initialSourceSentinel = spanEquals(memory, SOURCE, SENTINEL_SOURCE);
            boolean initialDestinationSentinel = spanEquals(memory, DESTINATION, SENTINEL_DESTINATION);
            String initialSourceFile = "source-initial-before-first-list.bin";
            String initialDestinationFile = "destination-initial-before-first-list.bin";
            writeFile(output.resolve(initialSourceFile), snapshot(memory, SOURCE));
            writeFile(output.resolve(initialDestinationFile), snapshot(memory, DESTINATION));
            writeWords(memory, sourceListAddress, firstPacket);
            writeWords(memory, targetListAddress, secondPacket);
            writeWords(memory, sourceVerticesAddress, new int[] {
                0xFF0000FF, Float.floatToRawIntBits(2.0f), Float.floatToRawIntBits(2.0f), 0,
                0xFF0000FF, Float.floatToRawIntBits(8.0f), Float.floatToRawIntBits(8.0f), 0
            });
            writeWords(memory, targetVerticesAddress, new int[] {
                0x3F000000, 0x3F000000, 0xFFFFFFFF, 0x40000000, 0x40000000, 0,
                0x40D00000, 0x40D00000, 0xFFFFFFFF, 0x41000000, 0x41000000, 0
            });

            ListObservation sourceList = executeList(video, software, 1, sourceListAddress);
            byte[] sourceBeforeCpu = snapshot(memory, SOURCE);
            writeFile(output.resolve("source-after-first-list-before-cpu.bin"), sourceBeforeCpu);
            for (int y = 0; y < CPU_WRITE_HEIGHT; y++) {
                for (int x = 0; x < CPU_WRITE_WIDTH; x++) {
                    memory.write32(SOURCE + (y * STRIDE_WORDS + x) * 4, cpuTexel(x, y));
                }
            }
            boolean cpuPixelsExact = exactCpuPixels(memory);
            ListObservation targetList = executeList(video, software, 2, targetListAddress);
            boolean cpuPixelsAfterSecondExact = exactCpuPixels(memory);

            byte[] sourceTexture = snapshot(memory, SOURCE);
            byte[] destination = snapshot(memory, DESTINATION);
            String sourceTextureFile = "source-texture-after-cpu-and-second-list.bin";
            String destinationFile = "destination-after-second-list.bin";
            writeFile(output.resolve(sourceTextureFile), sourceTexture);
            writeFile(output.resolve(destinationFile), destination);

            int preservedFirstDrawColorPixels = retainedFirstDrawColors(memory);
            boolean sourceGuards = sourceGuardPreserved(memory);
            boolean destinationGuards = destinationGuardPreserved(memory);
            boolean destinationPatternExact = destinationPatternExact(memory);
            int changedInsideTarget = 0;
            for (int y = 0; y < PIXEL_HEIGHT; y++) {
                for (int x = 0; x < PIXEL_WIDTH; x++) {
                    if (memory.read32(DESTINATION + (y * STRIDE_WORDS + x) * 4) != SENTINEL_DESTINATION) {
                        changedInsideTarget++;
                    }
                }
            }
            boolean listsCompleted = sourceList.list.isDone() && sourceList.list.isFinished() && sourceList.list.isEnded() &&
                    targetList.list.isDone() && targetList.list.isFinished() && targetList.list.isEnded();
            boolean callbacksAttempted = sourceList.list.finishCallbackAttempted && sourceList.list.syncCallbackAttempted &&
                    targetList.list.finishCallbackAttempted && targetList.list.syncCallbackAttempted;
            boolean exactDrawCounts = sourceList.drawCalls == 1 && targetList.drawCalls == 1;
            boolean sourceCommandsExact = exactCommands(sourceList, firstPacket);
            boolean targetCommandsExact = exactCommands(targetList, secondPacket);
            boolean pixelsVisible = changedInsideTarget == 36 && destinationPatternExact;
            boolean passed = listsCompleted && callbacksAttempted && exactDrawCounts && sourceCommandsExact &&
                    targetCommandsExact && cpuPixelsExact && cpuPixelsAfterSecondExact &&
                    sourceGuards && destinationGuards && initialSourceSentinel && initialDestinationSentinel &&
                    preservedFirstDrawColorPixels == 32 && pixelsVisible;

            String json = observationsJson(sourceListAddress, targetListAddress, sourceVerticesAddress,
                    targetVerticesAddress, firstPacket, secondPacket, sourceList, targetList,
                    sourceCommandsExact, targetCommandsExact, cpuPixelsExact, cpuPixelsAfterSecondExact,
                    sourceGuards, destinationGuards, destinationPatternExact, changedInsideTarget,
                    preservedFirstDrawColorPixels, initialSourceSentinel, initialDestinationSentinel,
                    "source-after-first-list-before-cpu.bin", sourceTextureFile, destinationFile,
                    initialSourceFile, initialDestinationFile);
            json = json.replace("\"status\":\"observed\",\"passed\":true",
                    "\"status\":\"" + (passed ? "passed" : "rejected") + "\",\"passed\":" + passed);
            Files.write(output.resolve("observation.json"), (json + "\n").getBytes("UTF-8"));
            System.out.println(json);
            if (!passed) System.exit(3);
        } catch (Throwable error) {
            error.printStackTrace(System.err);
            System.exit(2);
        } finally {
            RendererExecutor.exit();
        }
    }
}
