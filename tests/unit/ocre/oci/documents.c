/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The three JSON documents of an image. Most tests change one place of a valid document. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include "oci/document.h"

#include "fail_alloc.h"
#include "oci_fixture.h"

#define HEX_A			   "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define HEX_B			   "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"

#define OCI			   "application/vnd.oci.image."
#define TYPE_INDEX		   OCI "index.v1+json"
#define TYPE_MANIFEST		   OCI "manifest.v1+json"
#define TYPE_TAR		   OCI "layer.v1.tar"
#define TYPE_WASM_CONF		   "application/vnd.wasm.config.v0+json"

#define ENTRY(platform)		   "{\"mediaType\":\"" TYPE_MANIFEST "\",\"digest\":\"sha256:" HEX_A "\",\"size\":500" platform "}"
#define PLATFORM(os, architecture) ",\"platform\":{\"os\":\"" os "\",\"architecture\":\"" architecture "\"}"

static const char index_json[] =
	"{\"schemaVersion\":2,\"mediaType\":\"" TYPE_INDEX "\",\"manifests\":[" ENTRY(PLATFORM("wasip1", "wasm")) "]}";

static const char manifest_json[] =
	"{\"schemaVersion\":2,\"mediaType\":\"" TYPE_MANIFEST "\",\"config\":{\"mediaType\":\"" OCI
	"config.v1+json\",\"digest\":\"sha256:" HEX_A "\",\"size\":300},\"layers\":[{\"mediaType\":\"" TYPE_TAR
	"\",\"digest\":\"sha256:" HEX_B "\",\"size\":3072}]}";

static const char artifact_json[] =
	"{\"schemaVersion\":2,\"config\":{\"mediaType\":\"" TYPE_WASM_CONF "\",\"digest\":\"sha256:" HEX_A
	"\",\"size\":100},\"layers\":[{\"mediaType\":\"application/wasm\",\"digest\":\"sha256:" HEX_B
	"\",\"size\":8}]}";

static const char config_json[] =
	"{\"created\":\"1970-01-01T00:00:00Z\",\"os\":\"wasip1\",\"architecture\":\"wasm\",\"config\":{"
	"\"Entrypoint\":[\"/hello.wasm\",\"-v\"],\"Cmd\":[\"--port\",\"80\"],\"Env\":[\"A=b\",\"C=\"],"
	"\"WorkingDir\":\"/app\",\"User\":\"1000\",\"StopSignal\":\"SIGTERM\",\"Volumes\":{\"/data\":{},\"//a/./b/"
	"\":{},\"/data/\":{}},"
	"\"ExposedPorts\":{\"80/tcp\":{}},\"Labels\":{\"org.project-ocre.need.led\":\"/dev/led=pin,out\","
	"\"org.project-ocre.need.token\":\"env=TOKEN\",\"org.project-ocre.need.none\":\"\","
	"\"org.project-ocre.runtime\":\"wamr/wasip1\",\"org.project-ocre.aot\":\"wamr-6\","
	"\"org.project-ocre.later\":\"x\",\"title\":\"a=b\"}},"
	"\"rootfs\":{\"type\":\"layers\",\"diff_ids\":[\"sha256:" HEX_B "\"]}}";

/** A document with one change: the first occurrence of from is replaced. The message is a part of the reason. */
struct change {
	const char *from;
	const char *to;
	const char *message; /* NULL if the document is still valid */
};

static const struct ocre_oci_manifest one_layer = {.layers_count = 1};

void setUp(void)
{
}

void tearDown(void)
{
	fail_alloc_stop();
}

/* The copy has no zero at its end, so the sanitizer finds a read after it */

static struct bytes make_change(const char *document, const struct change *change)
{
	const char *place = strstr(document, change->from);
	struct bytes bytes = {0};

	TEST_ASSERT_NOT_NULL_MESSAGE(place, change->from);
	bytes_add(&bytes, document, place - document);
	bytes_add_text(&bytes, change->to);
	bytes_add_text(&bytes, place + strlen(change->from));

	return bytes;
}

static struct bytes copy_text(const char *text)
{
	struct bytes bytes = {0};

	bytes_add_text(&bytes, text);

	return bytes;
}

static int parse_index(struct bytes text, struct ocre_oci_index *index)
{
	struct ocre_error error = {0};
	const int rc = ocre_oci_index_parse((const char *)text.data, text.size, index, &error);

	bytes_free(&text);

	return check_error(rc, &error);
}

static int parse_manifest(struct bytes text, struct ocre_oci_manifest *manifest)
{
	struct ocre_error error = {0};
	const int rc = ocre_oci_manifest_parse((const char *)text.data, text.size, manifest, &error);

	bytes_free(&text);

	return check_error(rc, &error);
}

static int parse_config(struct bytes text, const struct ocre_oci_manifest *manifest, const char *platform,
			struct ocre_oci_config *config)
{
	struct ocre_error error = {0};
	const int rc = ocre_oci_config_parse((const char *)text.data, text.size, manifest, platform, config, &error);

	bytes_free(&text);

	return check_error(rc, &error);
}

static void check_change(const struct change *change, int rc)
{
	if (!change->message) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, error_text);
		return;
	}

	TEST_ASSERT_EQUAL_INT_MESSAGE(-1, rc, change->to);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error_text, change->message), error_text);
}

/* The same mistakes are possible in all of them */

static void test_index(void)
{
	static const struct change changes[] = {
		{"{", "[", "The image is not valid: in the index, it is not JSON"},
		{"\"schemaVersion\":2,", "", "'schemaVersion' is missing"},
		{":2,", ":1,", "only version 2"},
		{":2,", ":2.0,", "only version 2"},
		{":2,", ":\"2\",", "'schemaVersion' has the wrong type"},
		{":2,", ":2,\"schemaVersion\":2,", "'schemaVersion' is there twice"},
		{":2,", ":2,\"schema\\u0056ersion\":2,", "'schemaVersion' is there twice"},
		{TYPE_INDEX, TYPE_MANIFEST, "its type is '" TYPE_MANIFEST "'"},
		{TYPE_INDEX, "\\u001b[2J", "its type is '\\u001b[2J'"},
		{"\"mediaType\":\"" TYPE_INDEX "\",", "", NULL},
		{"\"mediaType\":\"" TYPE_INDEX "\"", "\"mediaType\":null", NULL},
		{"\"mediaType\":\"" TYPE_INDEX "\"", "\"mediaType\":1", "'mediaType' has the wrong type"},

		/* It could be read as a manifest too: CVE-2021-41190 */

		{"\"manifests\"", "\"layers\":[],\"manifests\"", "'layers' does not belong there"},
		{"\"manifests\"", "\"config\":{},\"manifests\"", "'config' does not belong there"},
		{"\"manifests\"", "\"config\":null,\"manifests\"", "'config' does not belong there"},

		{"\"manifests\"", "\"manifest\"", "'manifests' is missing"},
		{"\"manifests\":[", "\"manifests\":[],\"x\":[", "'manifests' has 0 entries"},
		{"\"manifests\":[", "\"manifests\":[1,", "something that is not an object"},
		{"\"manifests\":[", "\"manifests\":{\"a\":1},\"x\":[", "'manifests' has the wrong type"},
		{"\"size\":500", "\"size\":-1", "a size is not valid"},
		{"\"size\":500", "\"size\":5.5", "a size is not valid"},
		{"\"size\":500", "\"size\":9223372036854775808", "a size is not valid"},
		{"\"size\":500", "\"size\":65537", "is larger than 65536 bytes"},
		{"\"size\":500", "\"size\":65536", NULL},
		{"\"size\":500", "\"x\":500", "'size' is missing"},
		{"\"size\":500", "\"size\":500,\"size\":500", "'size' is there twice"},
		{"\"digest\"", "\"x\"", "'digest' is missing"},
		{"sha256:", "sha512:", "a digest has to be 'sha256:'"},
		{"sha256:a", "sha256:", "a digest has to be 'sha256:'"},
		{"sha256:a", "sha256:aa", "a digest has to be 'sha256:'"},
		{"sha256:a", "sha256:A", "a digest has to be 'sha256:'"},
		{"sha256:a", "sha256:/", "a digest has to be 'sha256:'"},
		{"sha256:a", "sha256:\\u0000", "a digest has to be 'sha256:'"},
		{"\"os\":\"wasip1\"", "\"os\":1", "'os' has the wrong type"},
		{"\"os\":\"wasip1\"", "\"os\":\"a/b\"", "'os' can only have letters, digits"},
		{"\"os\":\"wasip1\"", "\"os\":\"a\\u0000b\"", "'os' has a zero in it"},
		{"\"platform\":", "\"platform\":1,\"x\":", "'platform' has the wrong type"},
		{"\"platform\":", "\"artifactType\":1,\"platform\":", "'artifactType' has the wrong type"},
		{"\"platform\":", "\"annotations\":1,\"platform\":", "'annotations' has the wrong type"},
		{"\"platform\":", "\"annotations\":{\"io.containerd.image.name\":1},\"platform\":", "the wrong type"},
	};

	for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
		struct ocre_oci_index index;

		check_change(&changes[i], parse_index(make_change(index_json, &changes[i]), &index));
		ocre_oci_index_free(&index);
	}
}

static struct bytes make_index(const char *entries)
{
	const struct change change = {ENTRY(PLATFORM("wasip1", "wasm")), entries, NULL};

	return make_change(index_json, &change);
}

static struct bytes make_long_index(int count)
{
	struct bytes entries = {0};

	for (int i = 0; i < count; i++) {
		bytes_add_text(&entries, i ? "," ENTRY("") : ENTRY(""));
	}

	bytes_add(&entries, "", 1);

	struct bytes text = make_index((const char *)entries.data);

	bytes_free(&entries);

	return text;
}

static void test_index_limits(void)
{
	struct ocre_oci_index index;
	struct bytes text = {0};

	ASSERT_WORKS(parse_index(make_long_index(64), &index));
	TEST_ASSERT_EQUAL_size_t(64, index.count);
	ocre_oci_index_free(&index);
	ASSERT_FAILS("'manifests' has 65 entries. It can have 1 to 64", parse_index(make_long_index(65), &index));

	/* Exactly 64 KB, and one more byte */

	for (size_t size = 64 * 1024; size <= 64 * 1024 + 1; size++) {
		bytes_add(&text, NULL, size);
		memset(text.data, ' ', size);
		memcpy(text.data, index_json, sizeof(index_json) - 1);

		const int rc = parse_index(text, &index);

		text = (struct bytes){0};
		TEST_ASSERT_EQUAL_INT(size == 64 * 1024 ? 0 : -1, rc);
		ocre_oci_index_free(&index);
	}

	TEST_ASSERT_EQUAL_STRING("The image is not valid: in the index, it is larger than 65536 bytes", error_text);
}

static void test_index_entries(void)
{
	static const char entries[] = ENTRY(
		",\"annotations\":{\"io.containerd.image.name\":\"example.com/a:1\","
		"\"org.opencontainers.image.ref.name\":\"1\"}" PLATFORM(
			"wasi",
			"wasm32")) "," ENTRY(PLATFORM("unknown",
						      "unknown")) "," ENTRY(",\"artifactType\":"
									    "\"application/"
									    "vnd.dev.sigstore.bundle.v0.3+"
									    "json\"") "," ENTRY(",\"artifact"
												"Type\":"
												"\"" TYPE_WASM_CONF
												"\","
												"\"annotatio"
												"ns\":{"
												"\"org."
												"opencontain"
												"ers.image."
												"ref.name\":"
												"\"2\"}") "," ENTRY(","
														    "\""
														    "ar"
														    "ti"
														    "fa"
														    "ct"
														    "Ty"
														    "pe"
														    "\""
														    ":"
														    "\""
														    "\""
														    ","
														    "\""
														    "pl"
														    "at"
														    "fo"
														    "rm"
														    "\""
														    ":{"
														    "\""
														    "os"
														    "\""
														    ":"
														    "\""
														    "wa"
														    "si"
														    "p1"
														    "\""
														    ","
														    "\""
														    "ar"
														    "ch"
														    "it"
														    "ec"
														    "tu"
														    "re"
														    "\""
														    ":"
														    "\""
														    "ar"
														    "m"
														    "\""
														    ","
														    "\""
														    "va"
														    "ri"
														    "an"
														    "t"
														    "\""
														    ":"
														    "\""
														    "v8"
														    "m"
														    "\""
														    "}") ",{\"mediaType\":\"text/plain\",\"digest\":\"sha256:" HEX_B
															 "\",\"size\":9223372036854775807}," ENTRY(
																 ",\"platform\":{\"os\":\"linux\"}");
	static const struct {
		bool is_image;
		const char *platform;
		const char *name;
	} expected[] = {
		{true, "wasip1/wasm", "example.com/a:1"},
		{false, "unknown/unknown", NULL},
		{false, NULL, NULL},
		{true, NULL, "2"},
		{true, "wasip1/arm/v8m", NULL},
		{false, NULL, NULL},
		{true, NULL, NULL},
	};
	struct ocre_oci_index index;

	ASSERT_WORKS(parse_index(make_index(entries), &index));
	TEST_ASSERT_EQUAL_size_t(7, index.count);

	for (size_t i = 0; i < 7; i++) {
		TEST_ASSERT_EQUAL_INT(expected[i].is_image, index.entries[i].is_image);
		TEST_ASSERT_EQUAL_STRING(expected[i].platform, index.entries[i].platform);
		TEST_ASSERT_EQUAL_STRING(expected[i].name, index.entries[i].name);
	}

	TEST_ASSERT_EACH_EQUAL_HEX8(0xaa, index.entries[0].descriptor.digest, OCRE_OCI_DIGEST_SIZE);
	TEST_ASSERT_EQUAL_UINT64(500, index.entries[0].descriptor.size);
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_MEDIA_MANIFEST, index.entries[0].descriptor.media);
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_MEDIA_OTHER, index.entries[5].descriptor.media);
	TEST_ASSERT_EQUAL_UINT64(INT64_MAX, index.entries[5].descriptor.size);
	ocre_oci_index_free(&index);
}

static int select_entry(const char *entries, const char *const *platforms, struct ocre_oci_index *index)
{
	struct ocre_error error = {0};

	ASSERT_WORKS(parse_index(make_index(entries), index));

	const struct ocre_oci_index_entry *entry = ocre_oci_index_select(index, platforms, &error);
	const int i = entry ? (int)(entry - index->entries) : -1;

	ocre_oci_index_free(index);

	return check_error(i, &error);
}

static void test_select(void)
{
	static const char *const linux_only[] = {"wasip1/arm64", "wasip1/wasm/lime1", "wasip1/wasm", NULL};
	static const char all[] = ENTRY(PLATFORM("linux", "amd64")) "," ENTRY(PLATFORM("wasip1", "wasm")) "," ENTRY(
		",\"platform\":{\"os\":\"wasip1\",\"architecture\":\"wasm\","
		"\"variant\":\"lime1\"}") "," ENTRY(PLATFORM("wasi", "arm64"));
	static const char others[] = ENTRY(PLATFORM("linux", "amd64")) "," ENTRY(
		PLATFORM("unknown", "unknown")) "," ENTRY(PLATFORM("linux", "arm64")) "," ENTRY("");
	struct ocre_oci_index index;

	/* The best one, and not the first one of the image */

	TEST_ASSERT_EQUAL_INT(3, select_entry(all, linux_only, &index));
	TEST_ASSERT_EQUAL_INT(2, select_entry(all, linux_only + 1, &index));
	TEST_ASSERT_EQUAL_INT(1, select_entry(all, linux_only + 2, &index));

	/* The only image, which does not say its platform */

	TEST_ASSERT_EQUAL_INT(1, select_entry(ENTRY(PLATFORM("unknown", "unknown")) "," ENTRY(""), linux_only, &index));

	/* With others, nobody knows which one it is */

	TEST_ASSERT_EQUAL_INT(-1, select_entry(others, linux_only + 1, &index));
	TEST_ASSERT_EQUAL_STRING("The image has linux/amd64 and linux/arm64. Ocre runs: wasip1/wasm/lime1, wasip1/wasm",
				 error_text);
	TEST_ASSERT_EQUAL_INT(-1, select_entry(ENTRY("") "," ENTRY(""), linux_only + 2, &index));
	TEST_ASSERT_EQUAL_STRING("The image has no platform. Ocre runs: wasip1/wasm", error_text);
}

/* A list of platforms that is too long for the message */

static void test_select_long_list(void)
{
	static const char *const platforms[] = {"wasip1/wasm", NULL};
	struct ocre_oci_index index;
	struct bytes entries = {0};

	for (int i = 0; i < 40; i++) {
		bytes_add_text(&entries,
			       i ? "," ENTRY(PLATFORM("linux", "mips64le")) : ENTRY(PLATFORM("linux", "mips64le")));
	}

	bytes_add(&entries, "", 1);
	ASSERT_FAILS("The image has linux/mips64le and ", select_entry((const char *)entries.data, platforms, &index));
	bytes_free(&entries);
}

static void test_platform_check(void)
{
	static const char *const platforms[] = {"wasip1/wasm/lime1", "wasip1/wasm", NULL};
	struct ocre_error error = {0};

	TEST_ASSERT_EQUAL_INT(0, ocre_oci_platform_check("wasip1/wasm", platforms, &error));

	const int rc = ocre_oci_platform_check("linux/amd64", platforms, &error);

	TEST_ASSERT_EQUAL_INT(-1, check_error(rc, &error));
	TEST_ASSERT_EQUAL_STRING("The image has linux/amd64. Ocre runs: wasip1/wasm/lime1, wasip1/wasm", error_text);
}

static void test_format_check(void)
{
	static const char *const formats[] = {"wamr-6", "other-1", NULL};
	struct ocre_error error = {0};

	TEST_ASSERT_TRUE(ocre_oci_is_compiled("wasip1/arm64"));
	TEST_ASSERT_TRUE(ocre_oci_is_compiled("wasip1/arm/v8m"));
	TEST_ASSERT_TRUE(ocre_oci_is_compiled("wasip1/wasm64"));
	TEST_ASSERT_FALSE(ocre_oci_is_compiled("wasip1/wasm"));
	TEST_ASSERT_FALSE(ocre_oci_is_compiled("wasip1/wasm/lime1"));
	TEST_ASSERT_FALSE(ocre_oci_is_compiled("sample/script"));

	TEST_ASSERT_EQUAL_INT(0, ocre_oci_format_check("other-1", formats, &error));
	ASSERT_FAILS("The program is compiled for 'wamr-7', and this Ocre runs 'wamr-6, other-1'. Compile it again "
		     "with the compiler of this version",
		     check_error(ocre_oci_format_check("wamr-7", formats, &error), &error));
	error = (struct ocre_error){0};
	ASSERT_FAILS("the image has no label 'org.project-ocre.aot'",
		     check_error(ocre_oci_format_check(NULL, formats, &error), &error));
	error = (struct ocre_error){0};
	ASSERT_FAILS("this Ocre runs only WebAssembly",
		     check_error(ocre_oci_format_check("wamr-6", formats + 2, &error), &error));
}

static void test_manifest(void)
{
	static const struct change changes[] = {
		{"{", "", "The image is not valid: in the manifest, it is not JSON"},
		{TYPE_MANIFEST, TYPE_INDEX, "its type is"},
		{"\"config\"", "\"manifests\":[],\"config\"", "'manifests' does not belong there"},
		{"\"config\"", "\"x\"", "'config' is missing"},
		{"\"config\"", "\"config\":{},\"config\"", "'config' is there twice"},
		{"\"size\":300", "\"size\":65537", "a config is larger than 65536 bytes"},
		{"\"layers\"", "\"x\"", "'layers' is missing"},
		{"\"layers\":[", "\"layers\":[],\"x\":[", "'layers' has 0 entries"},
		{"\"layers\":[", "\"layers\":[null,", "something that is not an object"},
		{TYPE_TAR, TYPE_TAR "+gzip", NULL},
		{TYPE_TAR, "application/vnd.docker.image.rootfs.diff.tar.gzip", NULL},
		{TYPE_TAR, TYPE_TAR "+zstd",
		 "Layer 1 is compressed with zstd. Build the image with 'compression=gzip' or "
		 "'compression=uncompressed'"},
		{TYPE_TAR, "application/vnd.oci.image.layer.nondistributable.v1.tar", "which Ocre does not read"},
		{TYPE_TAR, "application/wasm", "Layer 1 has the type 'application/wasm', which Ocre does not read"},
		{OCI "config.v1+json", "application/vnd.docker.container.image.v1+json", NULL},
		{OCI "config.v1+json", "application/vnd.cncf.helm.config.v1+json",
		 "This is not an image of a container"},
		{"\"config\"", "\"artifactType\":1,\"config\"", NULL},
	};

	for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
		struct ocre_oci_manifest manifest;

		check_change(&changes[i], parse_manifest(make_change(manifest_json, &changes[i]), &manifest));
		ocre_oci_manifest_free(&manifest);
	}
}

static struct bytes make_long_manifest(int count)
{
	const char *layer = strstr(manifest_json, "{\"mediaType\":\"" TYPE_TAR);
	struct bytes text = {0};

	bytes_add(&text, manifest_json, layer - manifest_json);

	for (int i = 1; i < count; i++) {
		bytes_add(&text, layer, strlen(layer) - 2);
		bytes_add_text(&text, ",");
	}

	bytes_add_text(&text, layer);

	return text;
}

static void test_manifest_limits(void)
{
	struct ocre_oci_manifest manifest;

	ASSERT_WORKS(parse_manifest(make_long_manifest(32), &manifest));
	TEST_ASSERT_EQUAL_size_t(32, manifest.layers_count);
	TEST_ASSERT_FALSE(manifest.is_artifact);
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_MEDIA_CONFIG, manifest.config.media);
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_MEDIA_TAR, manifest.layers[31].media);
	TEST_ASSERT_EQUAL_UINT64(3072, manifest.layers[31].size);
	TEST_ASSERT_EACH_EQUAL_HEX8(0xbb, manifest.layers[31].digest, OCRE_OCI_DIGEST_SIZE);
	ocre_oci_manifest_free(&manifest);
	ASSERT_FAILS("'layers' has 33 entries", parse_manifest(make_long_manifest(33), &manifest));
}

static void test_artifact(void)
{
	static const struct change changes[] = {
		{"{", "{", NULL},
		{TYPE_WASM_CONF "\"", "application/vnd.oci.empty.v1+json\"", "This is not an image of a container"},
		{"application/wasm", TYPE_TAR, "which Ocre does not read"},
		{"\"layers\":[", "\"layers\":[{},", "'layers' has 2 entries. It can have 1 to 1"},

		/* As "oras push --artifact-type" writes it */

		{"\"config\":{\"mediaType\":\"" TYPE_WASM_CONF,
		 "\"artifactType\":\"" TYPE_WASM_CONF
		 "\",\"config\":{\"mediaType\":\"application/vnd.oci.empty.v1+json",
		 NULL},
		{"\"config\":{\"mediaType\":\"" TYPE_WASM_CONF,
		 "\"artifactType\":\"" TYPE_WASM_CONF "\",\"config\":{\"mediaType\":\"text/plain",
		 "This is not an image of a container, but '" TYPE_WASM_CONF "'"},
		{"\"config\":{\"mediaType\":\"" TYPE_WASM_CONF,
		 "\"artifactType\":1,\"config\":{\"mediaType\":\"application/vnd.oci.empty.v1+json",
		 "'artifactType' has the wrong type"},
	};

	for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
		struct ocre_oci_manifest manifest;
		const int rc = parse_manifest(make_change(artifact_json, &changes[i]), &manifest);

		check_change(&changes[i], rc);
		TEST_ASSERT_TRUE(rc || manifest.is_artifact);
		ocre_oci_manifest_free(&manifest);
	}
}

static void test_config(void)
{
	static const struct change changes[] = {
		{"{", "", "The image is not valid: in the config, it is not JSON"},
		{"\"os\"", "\"x\"", "it does not say its platform"},
		{"\"architecture\"", "\"x\"", "it does not say its platform"},
		{"\"os\"", "\"os\":\"linux\",\"os\"", "'os' is there twice"},
		{"\"wasm\"", "\"wasm\",\"variant\":\"lime1\"",
		 "the platform is 'wasip1/wasm/lime1', but in the index "
		 "it is 'wasip1/wasm'"},
		{"\"wasip1\"", "\"wasi\"", NULL},
		{"\"wasm\"", "\"wasm32\"", NULL},
		{"\"config\":", "\"config\":1,\"x\":", "'config' has the wrong type"},
		{"\"config\":", "\"config\":null,\"x\":",
		 "The image does not say which program to run. Add to the Containerfile: ENTRYPOINT "
		 "[\"/hello.wasm\"]"},
		{"\"config\":", "\"x\":", "does not say which program to run"},
		{"[\"/hello.wasm\",\"-v\"],\"Cmd\":[\"--port\",\"80\"]", "[],\"Cmd\":[]", "which program to run"},
		{"\"/hello.wasm\"", "\"\"", "which program to run"},
		{"\"/hello.wasm\",\"-v\"", "\"/bin/sh\",\"-c\",\"/hello.wasm\"",
		 "The image runs a shell, '/bin/sh -c'. Write the entrypoint as a list: ENTRYPOINT "
		 "[\"/hello.wasm\"]"},
		{"\"/hello.wasm\"", "\"/../hello.wasm\"",
		 "'/../hello.wasm' cannot be the path of a program in the image"},
		{"\"/hello.wasm\"", "\"/\"", "'/' cannot be the path of a program in the image"},
		{"\"/hello.wasm\"", "\"a\\u0000b\"", "'Entrypoint' has a string with a zero in it"},
		{"\"/hello.wasm\"", "1", "'Entrypoint' has something that is not a string"},
		{"\"Entrypoint\"", "\"Entrypoint\":\"/hello.wasm\",\"x\"", "'Entrypoint' has the wrong type"},
		{"\"Cmd\"", "\"Cmd\":null,\"x\"", NULL},
		{"\"Cmd\"", "\"Cmd\":1,\"x\"", "'Cmd' has the wrong type"},
		{"\"A=b\"", "\"A\"", "'A' is not NAME=VALUE"},
		{"\"A=b\"", "\"=b\"", "'=b' is not NAME=VALUE"},
		{"\"Volumes\"", "\"Volumes\":[],\"x\"", "'Volumes' has the wrong type"},
		{"\"/data\"", "\"data\"", "a volume is not the absolute path of a directory"},
		{"\"/data\"", "\"/a/../../data\"", "a volume is not the absolute path of a directory"},
		{"\"/data\"", "\"/./\"", "a volume is not the absolute path of a directory"},
		{"\"title\":\"a=b\"", "\"title\":1", "'Labels' has something that is not a string"},
		{"\"title\"", "\"org.project-ocre.aot\"", "the label 'org.project-ocre.aot' is there twice"},
		{"\"title\"", "\"org.project-ocre.runtime\"", "the label 'org.project-ocre.runtime' is there twice"},
		{"\"title\":\"a=b\"", "\"org.project-ocre.need.led\":\"/a=null\"", "the need 'led' is there twice"},
		{"/dev/led=pin", "/dev/led=Pin", "The need 'led' is not valid: 'Pin' is not the name of a protocol"},
		{"\"WorkingDir\":\"/app\"", "\"WorkingDir\":1", "'WorkingDir' has the wrong type"},
		{"\"rootfs\"", "\"x\"", "'rootfs' is missing"},
		{"\"layers\"", "\"x\"", "the type of 'rootfs' is not 'layers'"},
		{"\"diff_ids\"", "\"x\"", "'diff_ids' is missing"},
		{"\"diff_ids\":[", "\"diff_ids\":[1,", "'diff_ids' has 2 entries, but there are 1 layers"},
		{"\"diff_ids\":[", "\"diff_ids\":[],\"x\":[", "'diff_ids' has 0 entries"},
		{"\"diff_ids\":[\"sha256", "\"diff_ids\":[1],\"x\":[\"", "a digest has to be"},
		{"\"diff_ids\":[\"sha256:", "\"diff_ids\":[\"sha256:b", "a digest has to be"},
	};

	for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
		struct ocre_oci_config config;

		check_change(&changes[i],
			     parse_config(make_change(config_json, &changes[i]), &one_layer, "wasip1/wasm", &config));
		ocre_oci_config_free(&config);
	}
}

static void check_strings(const char *const *expected, size_t count, char *const *strings)
{
	for (size_t i = 0; i < count; i++) {
		TEST_ASSERT_EQUAL_STRING(expected[i], strings[i]);
	}

	TEST_ASSERT_NULL(strings[count]);
}

static void test_config_values(void)
{
	static const char *const labels[] = {"org.project-ocre.need.led",
					     "/dev/led=pin,out",
					     "org.project-ocre.need.token",
					     "env=TOKEN",
					     "org.project-ocre.need.none",
					     "",
					     "org.project-ocre.runtime",
					     "wamr/wasip1",
					     "org.project-ocre.aot",
					     "wamr-6",
					     "org.project-ocre.later",
					     "x",
					     "title",
					     "a=b"};
	struct ocre_oci_config config;

	ASSERT_WORKS(parse_config(copy_text(config_json), &one_layer, NULL, &config));
	TEST_ASSERT_EQUAL_STRING("wasip1/wasm", config.platform);
	TEST_ASSERT_EQUAL_STRING("1970-01-01T00:00:00Z", config.created);
	TEST_ASSERT_EQUAL_STRING("hello.wasm", config.program);
	TEST_ASSERT_EQUAL_STRING("/app", config.workdir);
	TEST_ASSERT_EQUAL_STRING("1000", config.user);
	TEST_ASSERT_EQUAL_STRING("SIGTERM", config.stop_signal);
	check_strings((const char *const[]){"/hello.wasm", "-v"}, 2, config.entrypoint);
	check_strings((const char *const[]){"--port", "80"}, 2, config.command);
	check_strings((const char *const[]){"A=b", "C="}, 2, config.environment);
	check_strings((const char *const[]){"/data", "/a/b"}, 2, config.volumes);
	check_strings((const char *const[]){"80/tcp"}, 1, config.ports);
	check_strings(labels, sizeof(labels) / sizeof(labels[0]), config.labels);
	TEST_ASSERT_EQUAL_STRING("wamr/wasip1", config.runtime);
	TEST_ASSERT_EQUAL_STRING("wamr-6", config.aot);

	/* The one with an empty value was removed */

	TEST_ASSERT_EQUAL_size_t(2, config.needs_count);
	TEST_ASSERT_EQUAL_STRING("led", config.needs[0].name);
	TEST_ASSERT_EQUAL_STRING("/dev/led", config.needs[0].subject);
	TEST_ASSERT_EQUAL_STRING("TOKEN", config.needs[1].subject);
	TEST_ASSERT_EACH_EQUAL_HEX8(0xbb, config.diff_ids[0], OCRE_OCI_DIGEST_SIZE);
	ocre_oci_config_free(&config);
}

/* A relative path begins in WORKDIR */

static void test_program_path(void)
{
	static const struct {
		const char *entrypoint;
		const char *workdir;
		const char *program;
	} cases[] = {
		{"/hello.wasm", "/app", "hello.wasm"}, {"hello.wasm", "/app/", "app/hello.wasm"},
		{"./hello.wasm", "", "hello.wasm"},    {"bin//hello.wasm", "/", "bin/hello.wasm"},
		{"hello.wasm", "/a/../b", NULL},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		struct ocre_oci_config config;
		char text[512];

		snprintf(text, sizeof(text),
			 "{\"os\":\"wasip1\",\"architecture\":\"wasm\",\"config\":{\"Cmd\":[\"%s\"],"
			 "\"WorkingDir\":\"%s\"},\"rootfs\":{\"type\":\"layers\",\"diff_ids\":[\"sha256:" HEX_A "\"]}}",
			 cases[i].entrypoint, cases[i].workdir);

		const int rc = parse_config(copy_text(text), &one_layer, NULL, &config);

		TEST_ASSERT_EQUAL_INT(cases[i].program ? 0 : -1, rc);
		TEST_ASSERT_EQUAL_STRING(cases[i].program, config.program);
		ocre_oci_config_free(&config);
	}
}

/* An artifact has no settings. Some tools write a wrong platform, or nothing at all. */

static void test_artifact_config(void)
{
	static const struct ocre_oci_manifest artifact = {.is_artifact = true, .layers_count = 1};
	struct ocre_oci_config config;

	ASSERT_WORKS(parse_config(copy_text("{}"), &artifact, NULL, &config));
	TEST_ASSERT_NULL(config.platform);
	TEST_ASSERT_NULL(config.program);
	TEST_ASSERT_NULL(config.diff_ids);
	TEST_ASSERT_NULL(config.labels[0]);
	ocre_oci_config_free(&config);

	ASSERT_WORKS(parse_config(copy_text(config_json), &artifact, "wasip2/wasm", &config));
	TEST_ASSERT_EQUAL_STRING("wasip1/wasm", config.platform);
	TEST_ASSERT_NULL(config.entrypoint[0]);
	TEST_ASSERT_EQUAL_size_t(0, config.needs_count);
	ocre_oci_config_free(&config);

	/* What wkg writes for a module. In an image, it is really the platform. */

	static const char wkg[] = "{\"architecture\":\"wasm\",\"os\":\"wasip2\",\"component\":{\"exports\":[]}}";

	ASSERT_WORKS(parse_config(copy_text(wkg), &artifact, NULL, &config));
	TEST_ASSERT_EQUAL_STRING("wasip1/wasm", config.platform);
	ocre_oci_config_free(&config);
}

/* The labels of these tests: the needs from 0 to count - 1 */

static struct bytes make_labels(int count, const char *format)
{
	struct bytes labels = {0};
	char text[128];

	for (int i = 0; i < count; i++) {
		snprintf(text, sizeof(text), format, i);
		bytes_add_text(&labels, text);
	}

	bytes_add_text(&labels, "\"title\":\"\"");
	bytes_add(&labels, "", 1);

	const struct change change = {"\"title\":\"a=b\"", (const char *)labels.data, NULL};
	struct bytes text_bytes = make_change(config_json, &change);

	bytes_free(&labels);

	return text_bytes;
}

static void test_config_limits(void)
{
	static const char need[] = "\"org.project-ocre.need.n%d\":\"/x=null\",";
	struct ocre_oci_config config;

	/* The document already has two needs and seven labels */

	ASSERT_WORKS(parse_config(make_labels(30, need), &one_layer, NULL, &config));
	TEST_ASSERT_EQUAL_size_t(32, config.needs_count);
	ocre_oci_config_free(&config);
	ASSERT_FAILS("The image is not valid: it has more than 32 needs",
		     parse_config(make_labels(31, need), &one_layer, NULL, &config));

	ASSERT_WORKS(parse_config(make_labels(249, "\"l%d\":\"\","), &one_layer, NULL, &config));
	ocre_oci_config_free(&config);
	ASSERT_FAILS("'Labels' has more than 256 entries",
		     parse_config(make_labels(250, "\"l%d\":\"\","), &one_layer, NULL, &config));
}

/* Every allocation fails once. The sanitizer finds what is not freed. */

static void test_without_memory(void)
{
	static const char entry[] =
		ENTRY(",\"annotations\":{\"io.containerd.image.name\":\"a\"}" PLATFORM("wasip1", "wasm"));
	struct ocre_oci_manifest manifest;
	struct ocre_oci_config config;
	struct ocre_oci_index index;
	struct bytes index_text = make_index(entry);
	bool failed = true;
	int count = 0;

	for (int n = 1; failed; n++) {
		struct ocre_error errors[3] = {0};
		int rc[3];

		fail_alloc_start(n);
		rc[0] = ocre_oci_index_parse((const char *)index_text.data, index_text.size, &index, &errors[0]);
		rc[1] = ocre_oci_manifest_parse(manifest_json, strlen(manifest_json), &manifest, &errors[1]);
		rc[2] = ocre_oci_config_parse(config_json, strlen(config_json), &one_layer, NULL, &config, &errors[2]);
		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, rc[0] + rc[1] + rc[2]);

		for (int i = 0; i < 3; i++) {
			if (check_error(rc[i], &errors[i])) {
				TEST_ASSERT_EQUAL_STRING("There is not enough memory", error_text);
				count++;
			}
		}

		ocre_oci_index_free(&index);
		ocre_oci_manifest_free(&manifest);
		ocre_oci_config_free(&config);
	}

	TEST_ASSERT_GREATER_THAN_INT(20, count);
	bytes_free(&index_text);
}

/* The date is shown to the user. One that is not valid is left out, and the image works. */

static void test_dates(void)
{
	static const struct {
		const char *text;
		bool valid;
	} dates[] = {
		{"2026-12-30T09:15:00Z", true},
		{"2026-12-30T09:15:00.123456789Z", true},
		{"2026-12-30T09:15:00+01:00", true},
		{"2026-12-30T09:15:00.1-01:30", true},
		{"", false},
		{"2026-12-30", false},
		{"2026-12-30T09:15:00", false},
		{"2026-12-30T09:15:00.Z", false},
		{"2026-12-30 09:15:00Z", false},
		{"2026-12-30T09:15:00Z ", false},
		{"2026-12-30T09:15:00+0100", false},
		{"2026-12-30T09:15:00+01:00Z", false},
		{"\\u001b[31m", false},
		{"2026-12-30T09:15:0\\u00e9Z", false},
	};

	for (size_t i = 0; i < sizeof(dates) / sizeof(dates[0]); i++) {
		const struct change change = {"1970-01-01T00:00:00Z", dates[i].text, NULL};
		struct ocre_oci_config config;

		ASSERT_WORKS(parse_config(make_change(config_json, &change), &one_layer, NULL, &config));

		if (dates[i].valid) {
			TEST_ASSERT_EQUAL_STRING(dates[i].text, config.created);
		} else {
			TEST_ASSERT_NULL_MESSAGE(config.created, dates[i].text);
		}

		ocre_oci_config_free(&config);
	}
}

int main(void)
{
	UNITY_BEGIN();

	RUN_TEST(test_index);
	RUN_TEST(test_index_limits);
	RUN_TEST(test_index_entries);
	RUN_TEST(test_select);
	RUN_TEST(test_select_long_list);
	RUN_TEST(test_platform_check);
	RUN_TEST(test_format_check);
	RUN_TEST(test_manifest);
	RUN_TEST(test_manifest_limits);
	RUN_TEST(test_artifact);
	RUN_TEST(test_config);
	RUN_TEST(test_config_values);
	RUN_TEST(test_program_path);
	RUN_TEST(test_artifact_config);
	RUN_TEST(test_config_limits);
	RUN_TEST(test_without_memory);

	RUN_TEST(test_dates);
	return UNITY_END();
}
