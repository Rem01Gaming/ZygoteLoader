package com.v7878.zygisk.gradle.tasks;

import com.v7878.zygisk.gradle.Utils;

import org.gradle.api.DefaultTask;
import org.gradle.api.GradleException;
import org.gradle.api.file.ConfigurableFileCollection;
import org.gradle.api.file.DirectoryProperty;
import org.gradle.api.provider.Property;
import org.gradle.api.tasks.Input;
import org.gradle.api.tasks.InputFiles;
import org.gradle.api.tasks.OutputDirectory;
import org.gradle.api.tasks.PathSensitive;
import org.gradle.api.tasks.PathSensitivity;
import org.gradle.api.tasks.TaskAction;

import java.io.File;
import java.io.IOException;
import java.io.UncheckedIOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;

/**
 * Writes the module id into the id slot of libzygisk_loader.so (see companion.cpp) so the root
 * companion can locate the module directory without being handed a file descriptor.
 * Output layout: zygisk/&lt;abi&gt;.so
 */
public abstract class PatchModuleIdTask extends DefaultTask {
    // must match ModuleIdSlot::magic in companion.cpp
    private static final byte[] MAGIC = "ZL_MOD_ID_SLOT!1".getBytes(StandardCharsets.US_ASCII);
    private static final int ID_CAPACITY = 64;

    @InputFiles
    @PathSensitive(PathSensitivity.NAME_ONLY)
    public abstract ConfigurableFileCollection getLibraries();

    @Input
    public abstract Property<String> getModuleId();

    @OutputDirectory
    public abstract DirectoryProperty getDestinationDirectory();

    @TaskAction
    public void doAction() throws IOException {
        String id = getModuleId().get();
        byte[] idBytes = id.getBytes(StandardCharsets.US_ASCII);
        if (idBytes.length == 0 || idBytes.length >= ID_CAPACITY) {
            throw new GradleException("module id \"" + id + "\" must be 1.." + (ID_CAPACITY - 1) + " ASCII chars");
        }

        File out = getDestinationDirectory().get().getAsFile();
        getProject().delete(out);
        File zygiskDir = new File(out, "zygisk");
        if (!zygiskDir.mkdirs()) throw new GradleException("cannot create " + zygiskDir);

        getLibraries().getAsFileTree().visit(Utils.files(details -> {
            // lib/<abi>/libzygisk_loader.so
            String[] segments = details.getRelativePath().getSegments();
            if (segments.length != 3) return;
            String abi = segments[1];

            try {
                byte[] data = Files.readAllBytes(details.getFile().toPath());
                int index = indexOf(data, MAGIC, 0);
                if (index < 0) {
                    throw new GradleException("module id slot not found in " + details.getRelativePath()
                            + " (runtime too old?)");
                }
                if (indexOf(data, MAGIC, index + 1) >= 0) {
                    throw new GradleException("multiple module id slots in " + details.getRelativePath());
                }
                int start = index + MAGIC.length;
                Arrays.fill(data, start, start + ID_CAPACITY, (byte) 0);
                System.arraycopy(idBytes, 0, data, start, idBytes.length);
                Files.write(new File(zygiskDir, abi + ".so").toPath(), data);
            } catch (IOException e) {
                throw new UncheckedIOException(e);
            }
        }));
    }

    private static int indexOf(byte[] data, byte[] pattern, int from) {
        outer:
        for (int i = from; i <= data.length - pattern.length; i++) {
            for (int j = 0; j < pattern.length; j++) {
                if (data[i + j] != pattern[j]) continue outer;
            }
            return i;
        }
        return -1;
    }
}
