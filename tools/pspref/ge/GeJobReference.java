/* SPDX-License-Identifier: GPL-3.0-only
 * Import a captured legal software-GE job into the maintained reference.
 * No game/firmware data are embedded. Callback bodies remain outside scope.
 */
import java.io.DataOutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.ArrayList;
import jpcsp.Clock;
import jpcsp.Emulator;
import jpcsp.Memory;
import jpcsp.HLE.Modules;
import jpcsp.HLE.kernel.types.PspGeList;
import jpcsp.graphics.GEProfiler;
import jpcsp.graphics.GeContext;
import jpcsp.graphics.VertexState;
import jpcsp.graphics.VideoEngine;
import jpcsp.graphics.RE.software.RESoftware;
import jpcsp.graphics.RE.software.RendererExecutor;
import jpcsp.graphics.RE.software.IRenderer;
import jpcsp.graphics.RE.IRenderingEngine;

public final class GeJobReference {
    private static final class SerialSoftware extends RESoftware {
        @Override protected void render(IRenderer renderer) {
            // Same original prepare/rasterizer, serial execution at the caller's
            // completed-job boundary. No opcode, pixel or initial state changes.
            if (renderer.prepare(context)) renderer.render();
        }
    }
    private static Object field(Object target, String name) throws Exception {
        java.lang.reflect.Field f = target.getClass().getDeclaredField(name);
        f.setAccessible(true); return f.get(target);
    }
    private static void set(Object target, String name, Object value) throws Exception {
        java.lang.reflect.Field f = target.getClass().getDeclaredField(name);
        f.setAccessible(true); f.set(target, value);
    }
    private static void initializeCpuBuffers(VideoEngine video, RESoftware renderer) throws Exception {
        // CPU-only allocation portion of VideoEngine.start(). Do not start its
        // optional window/GL-context thread in a software component fixture.
        java.lang.reflect.Method maximum = VideoEngine.class.getDeclaredMethod("setMaxTextureSize", int.class);
        maximum.setAccessible(true); maximum.invoke(video, 512);
        set(video, "bufferManager", renderer.getBufferManager());
        java.lang.reflect.Method allocate = VideoEngine.class.getDeclaredMethod("allocateDrawBuffer", int.class);
        allocate.setAccessible(true); allocate.invoke(video, (Integer)field(video, "drawBufferSizeInBytes"));
        int index = renderer.getBufferManager().genBuffer(renderer, IRenderingEngine.RE_ELEMENT_ARRAY_BUFFER,
            IRenderingEngine.RE_UNSIGNED_BYTE, (Integer)field(video, "indexDrawBufferSizeInBytes"), IRenderingEngine.RE_STREAM_DRAW);
        set(video, "indexBufferId", index);
        video.getContext().setDirty();
        video.projectionMatrixUpload.setChanged(true); video.modelMatrixUpload.setChanged(true);
        video.viewMatrixUpload.setChanged(true); video.textureMatrixUpload.setChanged(true);
        for (String name : new String[]{"lightingChanged", "textureChanged", "geBufChanged",
                "viewportChanged", "depthChanged", "materialChanged"}) set(video, name, Boolean.TRUE);
        set(video, "cachedInstructions", new java.util.HashMap<Integer, int[]>());
        // The original software backend cannot use VBO vertex caching.
        set(video, "useVertexCache", Boolean.FALSE);
        set(video, "previousPrim", 6); // PRIM_SPRITES, as in VideoEngine.start().
    }
    private static ByteBuffer bytes(Path path, int size) throws Exception {
        byte[] data = Files.readAllBytes(path);
        if (data.length != size) throw new IllegalArgumentException("Capture span size differs: " + path);
        return ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN);
    }
    private static void load(Memory memory, int address, ByteBuffer data) {
        for (int i = 0; i < data.capacity(); i += 4) memory.write32(address + i, data.getInt(i));
    }
    private static void save(Memory memory, Path path, int address, int size) throws Exception {
        ByteBuffer data = ByteBuffer.allocate(size).order(ByteOrder.LITTLE_ENDIAN);
        for (int i = 0; i < size; i += 4) data.putInt(i, memory.read32(address + i));
        Files.write(path, data.array());
    }
    private static final class ObservedList extends PspGeList {
        final ArrayList<Integer> words = new ArrayList<Integer>();
        boolean finish, sync;
        ObservedList() { super(1); }
        @Override public synchronized int readNextInstruction() {
            if (words.size() >= 2000000) throw new IllegalStateException("Reference fetch bound exceeded");
            int pc = getPc(); int op = super.readNextInstruction(); words.add(pc); words.add(op); return op;
        }
        @Override public synchronized void undoRead(int n) {
            super.undoRead(n);
            while (n-- > 0) { words.remove(words.size() - 1); words.remove(words.size() - 1); }
        }
        @Override public void pushFinishCallback(int argument) { finish = true; }
        @Override public void onGeListSyncDone() { sync = true; }
    }
    private static boolean stateCommand(int cmd) {
        if (cmd <= 0x0F || cmd == 0x13 || cmd == 0x14 || cmd == 0x2A || cmd == 0x2B ||
            (cmd >= 0x3A && cmd <= 0x41) || cmd == 0xC4 || cmd == 0xEA) return false;
        return cmd <= 0xF9;
    }
    private static void matrix(VideoEngine video, ByteBuffer state, int offset, int count, int command) {
        video.executeCommand(command << 24);
        for (int i = 0; i < count; i++)
            video.executeCommand(((command + 1) << 24) | ((state.getInt(offset + i * 4) >>> 8) & 0xFFFFFF));
    }
    public static void main(String[] args) {
        try {
            Path capture = Paths.get(args[0]), out = Paths.get(args[1]); Files.createDirectories(out);
            ByteBuffer meta = bytes(capture.resolve("ge-job-meta.bin"), 64);
            if (meta.getInt(0) != 0x314A4547 || meta.getInt(40) != 0 || meta.getInt(44) != 1 ||
                meta.getInt(48) != meta.getInt(56) || meta.getInt(52) != meta.getInt(60))
                throw new IllegalArgumentException("Incomplete/non-software/stalled capture");
            ByteBuffer state = bytes(capture.resolve("ge-job-pre.state"), 2708);
            ByteBuffer attrs = bytes(capture.resolve("ge-job-pre.vertex"), 20);
            GEProfiler.initialise();
            if (GEProfiler.isProfilerEnabled()) throw new IllegalStateException("Disable fixture profiling");
            java.lang.reflect.Field clock = Emulator.class.getDeclaredField("clock");
            clock.setAccessible(true); clock.set(null, new Clock());
            Memory memory = Memory.getInstance();
            load(memory, 0x08000000, bytes(capture.resolve("ge-job-pre.ram"), 0x02000000));
            load(memory, 0x04000000, bytes(capture.resolve("ge-job-pre.vram"), 0x00200000));
            boolean serial = args.length > 2 && args[2].equals("serial");
            VideoEngine video = VideoEngine.getInstance();
            RESoftware renderer = serial ? new SerialSoftware() : new RESoftware();
            renderer.setGeContext(video.getContext()); set(video, "re", renderer);
            Modules.sceDisplayModule.setRenderingEngine(renderer);
            set(Modules.sceDisplayModule, "useSoftwareRenderer", Boolean.TRUE); renderer.startDisplay();
            initializeCpuBuffers(video, renderer);
            ObservedList list = new ObservedList(); list.init(meta.getInt(8), meta.getInt(12), -1, null);
            set(video, "currentList", list);
            for (int cmd = 0; cmd < 256; cmd++) if (stateCommand(cmd))
                video.executeCommand((cmd << 24) | (state.getInt(cmd * 4) & 0xFFFFFF));
            matrix(video, state, 1024, 12, 0x3A); matrix(video, state, 1072, 12, 0x3C);
            matrix(video, state, 1120, 16, 0x3E); matrix(video, state, 1184, 12, 0x40);
            matrix(video, state, 1232, 96, 0x2A);
            int[] matrixCommands = {0x3A, 0x3C, 0x3E, 0x40, 0x2A};
            for (int i = 0; i < 5; i++) video.executeCommand((matrixCommands[i] << 24) | state.getInt(1616 + i * 4));
            GeContext context = video.getContext();
            context.vinfo.ptr_vertex = state.getInt(1672); context.vinfo.ptr_index = state.getInt(1676);
            context.baseOffset = 0; // The captured caller's run_list resets it at this boundary.
            short[] c16 = (short[])field(video, "clut_buffer16");
            int[] c32 = (int[])field(video, "clut_buffer32");
            for (int i = 0; i < 512; i++) c16[i] = state.getShort(1684 + i * 2);
            for (int i = 0; i < 256; i++) c32[i] = state.getInt(1684 + i * 4);
            set(video, "clutIsDirty", Boolean.FALSE);
            for (String name : new String[]{"v1", "v2"}) {
                VertexState v = (VertexState)field(video, name);
                for (int i = 0; i < 2; i++) v.t[i] = attrs.getFloat(i * 4);
                for (int i = 0; i < 3; i++) v.n[i] = attrs.getFloat((i + 2) * 4);
            }
            set(video, "currentList", null);
            video.pushDrawList(list); video.update(); RendererExecutor.getInstance().waitForRenderingCompletion();
            save(memory, out.resolve("reference-post.vram"), 0x04000000, 0x00200000);
            save(memory, out.resolve("reference-post.ram"), 0x08000000, 0x02000000);
            try (DataOutputStream f = new DataOutputStream(Files.newOutputStream(out.resolve("reference-commands.bin")))) {
                for (int word : list.words) f.writeInt(Integer.reverseBytes(word));
            }
            String result = "{\"status\":" + list.status + ",\"done\":" + list.isDone() +
                ",\"finished\":" + list.isFinished() + ",\"ended\":" + list.isEnded() +
                ",\"finish_callback_attempted\":" + list.finish + ",\"sync_callback_attempted\":" + list.sync +
                ",\"fetched_commands\":" + (list.words.size() / 2) + ",\"serial_raster_execution\":" + serial +
                ",\"callbacks_qualified\":false}";
            Files.write(out.resolve("observation.json"), (result + "\n").getBytes("UTF-8"));
            System.out.println(result);
            if (!list.isDone()) System.exit(3);
        } catch (Throwable e) { e.printStackTrace(System.err); System.exit(2); }
        finally { RendererExecutor.exit(); }
    }
}
