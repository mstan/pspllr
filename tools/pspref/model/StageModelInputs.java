// SPDX-License-Identifier: GPL-3.0-or-later
// Private reference compatibility staging. No keys or firmware are embedded.
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import libkirk.KirkEngine;

public final class StageModelInputs {
    private static Object field(Class<?> cls, String name) throws Exception {
        Field f=cls.getDeclaredField(name); f.setAccessible(true); return f.get(null);
    }
    private static void word(byte[] data, int off, int value) {
        for (int i=0;i<4;i++) data[off+i]=(byte)(value >>> (i*8));
    }
    private static String sha(byte[] data) throws Exception {
        StringBuilder text=new StringBuilder();
        for (byte b:MessageDigest.getInstance("SHA-256").digest(data)) text.append(String.format("%02x",b&255));
        return text.toString();
    }
    public static void main(String[] args) throws Exception {
        if (args.length!=4) throw new IllegalArgumentException("Expected raw root, private staged root, path list and report");
        Path rawRoot=Path.of(args[0]).toRealPath(), targetRoot=Path.of(args[1]).toRealPath();
        Class<?> consumer=Class.forName("JpcspCmd8ConsumerValidate");
        byte[] xor0=(byte[])field(consumer,"CHECK_KEYS0"), xor1=(byte[])field(consumer,"CHECK_KEYS1");
        int seed=(Integer)field(consumer,"KEYSEED");
        Method unsign=consumer.getDeclaredMethod("jpcspConsumerUnsign",byte[].class);unsign.setAccessible(true);
        KirkEngine.kirk_init(0x12345678ABCDEFL);
        List<String> observations=new ArrayList<>();
        for (String relative:Files.readAllLines(Path.of(args[2]),StandardCharsets.UTF_8)) {
            if (!relative.matches("[A-Za-z0-9_./-]+") || relative.contains("..")) throw new IllegalArgumentException("Unsafe staged path");
            Path source=rawRoot.resolve(relative).normalize(), target=targetRoot.resolve(relative).normalize();
            if (!source.startsWith(rawRoot) || !target.startsWith(targetRoot)) throw new IllegalArgumentException("Path escaped staging roots");
            byte[] raw=Files.readAllBytes(source), staged=raw.clone();
            boolean wrapper=raw.length>=4 && raw[0]=='~' && raw[1]=='P' && raw[2]=='S' && raw[3]=='P';
            boolean mutationRejected=false;
            if (wrapper) {
                if (raw.length<0x150 || xor0.length!=16 || xor1.length!=16) throw new IllegalArgumentException("Wrapper or consumer format differs");
                byte[] request=new byte[0x14+0xD0], encrypted=new byte[request.length];
                word(request,0,KirkEngine.KIRK_MODE_ENCRYPT_CBC);word(request,0xC,seed);word(request,0x10,0xD0);
                System.arraycopy(raw,0x110,request,0x14,0x40);
                System.arraycopy(raw,0x80,request,0x14+0x40,0x90);
                for(int i=0;i<0xD0;i++)request[0x14+i]^=xor0[i&15];
                int result=KirkEngine.sceUtilsBufferCopyWithRange(encrypted,0,encrypted.length,request,0,request.length,KirkEngine.KIRK_CMD_ENCRYPT_IV_FUSE);
                if(result!=KirkEngine.KIRK_OPERATION_SUCCESS)throw new IllegalStateException("Reference CMD5 failed");
                for(int i=0;i<0xD0;i++)staged[0x80+i]=(byte)(encrypted[0x14+i]^xor1[i&15]);
                if(!Arrays.equals((byte[])unsign.invoke(null,(Object)staged),raw))throw new IllegalStateException("Actual CMD8 consumer did not restore raw input");
                byte[] bad=staged.clone();bad[0x80]^=1;
                mutationRejected=!Arrays.equals((byte[])unsign.invoke(null,(Object)bad),raw);
                if(!mutationRejected)throw new IllegalStateException("CMD8 mutation escaped validation");
            }
            if(Files.exists(target) && !Arrays.equals(Files.readAllBytes(target),staged))throw new IllegalStateException("Staged profile collision");
            Files.createDirectories(target.getParent());Files.write(target,staged);
            if(!Arrays.equals(Files.readAllBytes(source),raw))throw new IllegalStateException("Owned input changed");
            observations.add("{\"path\":\""+relative+"\",\"raw_sha256\":\""+sha(raw)+"\",\"staged_sha256\":\""+sha(staged)
                +"\",\"wrapper\":"+wrapper+",\"actual_cmd8_roundtrip\":"+wrapper+",\"mutation_rejected\":"+mutationRejected+"}");
        }
        Files.writeString(Path.of(args[3]),"{\"schema\":\"psprecomp.model-input-stage.v1\",\"identity\":\"reference zero-key CMD5/CMD8 compatibility; not hardware keys\",\"files\":["
            +String.join(",",observations)+"]}\n",StandardCharsets.UTF_8);
    }
}
