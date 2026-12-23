/* Reads YouTube's kinds of reply (youtube.c). youtubetest: the checks; youtubetest FILE SEED N: damaged copies of a real reply. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/common/youtube.c"
static int bad; static void is(const char *what, const char *a, const char *b) { if (strcmp(a, b)) { printf("FAIL %s: \"%s\", not \"%s\"\n", what, a, b); bad++; } }
static void num(const char *what, int a, int b) { if (a != b) { printf("FAIL %s: %d, not %d\n", what, a, b); bad++; } }
#define V1 "{\"a\":[1,{\"videoRenderer\":{\"videoId\":\"abcdefghijk\",\"title\":{\"runs\":[{\"text\":\"Tom \\u0026 \"},{\"text\":\"\\\"Jerry\\\" \\ud83d\\ude00!\"}]},\"badges\":[{\"x\":\"}{\\\"]\"}],\"ownerText\":{\"runs\":[{\"text\":\"Someone\",\"navigationEndpoint\":{\"browseEndpoint\":{\"browseId\":\"UC1234567890123456789012\"}}}]},\"publishedTimeText\":{\"simpleText\":\"2 days ago\"},\"lengthText\":{\"simpleText\":\"1:02:03\"},\"viewCountText\":{\"simpleText\":\"37,701,377 views\"},\"shortViewCountText\":{\"simpleText\":\"37M views\"}}},{\"videoRenderer\":{\"videoId\":\"abcdefghijk\",\"title\":{\"simpleText\":\"twice\"}}}," \
    "{\"channelRenderer\":{\"channelId\":\"UCabcdefghijklmnopqrstuv\",\"title\":{\"simpleText\":\"A channel\"},\"videoCountText\":{\"simpleText\":\"1M subscribers\"}}}," \
    "{\"lockupViewModel\":{\"contentImage\":{\"t\":[{\"thumbnailBadgeViewModel\":{\"text\":\"7:45\"}}]},\"metadata\":{\"lockupMetadataViewModel\":{\"title\":{\"content\":\"Spring\"},\"metadata\":{\"contentMetadataViewModel\":{\"metadataRows\":[{\"metadataParts\":[{\"text\":{\"content\":\"Who\"}}]},{\"metadataParts\":[{\"text\":{\"content\":\"19M\"}},{\"text\":{\"content\":\"7y ago\"}}]}]}}}},\"contentId\":\"12345678901\",\"contentType\":\"LOCKUP_CONTENT_TYPE_VIDEO\"}}," \
    "{\"lockupViewModel\":{\"contentId\":\"PL1\",\"contentType\":\"LOCKUP_CONTENT_TYPE_PLAYLIST\"}},{\"continuationItemRenderer\":{\"continuationEndpoint\":{\"continuationCommand\":{\"token\":\"TOK%3D\",\"request\":\"CONTINUATION_REQUEST_TYPE_SEARCH\"}}}}]}"
#define F(tag, h, mt, u) "{\"itag\":" #tag ",\"url\":\"" u "\",\"mimeType\":\"" mt "\",\"height\":" #h ",\"width\":999,\"fps\":30,\"indexRange\":{\"start\":\"700\",\"end\":\"1" #tag "\"}},"
#define FM "[" F(137, 1080, "video/mp4; codecs=\\\"avc1.64\\\"", "p1080") F(134, 360, "video/mp4; codecs=\\\"avc1.4d\\\"", "p360") F(243, 360, "video/webm; codecs=\\\"vp9\\\"", "vp9") F(160, 144, "video/mp4; codecs=\\\"avc1.4d\\\"", "p144") F(133, 240, "video/mp4; codecs=\\\"avc1.4d\\\"", "https://x/?a=1\\u0026b=2") \
    F(139, 0, "audio/mp4; codecs=\\\"mp4a.40.5\\\"", "he") F(140, 0, "audio/mp4; codecs=\\\"mp4a.40.2\\\"", "aac") "{\"itag\":251}]"
int main(int c, char **v) {
    if (c > 3) {
        FILE *f = fopen(v[1], "rb"); if (!f) return 1;
        fseek(f, 0, 2); long n = ftell(f); rewind(f); char *a = malloc((size_t)n); if (fread(a, 1, (size_t)n, f) != (size_t)n) return 1;
        srand((unsigned)atoi(v[2]));
        for (int r = 0; r < atoi(v[3]); r++) {
            long m = rand() % 3 ? n : 1 + rand() % n; char *b = malloc((size_t)m + 1); memcpy(b, a, (size_t)m); b[m] = 0; const char *ch = "{}[]\"\\:,u0";
            for (int k = rand() % 60; k; k--) b[rand() % m] = rand() % 2 ? ch[rand() % 10] : (char)rand();
            cur = 0; pg[0].n = rand() % 3 ? 0 : 30; pg[0].kind = rand() % 6; collect(&pg[0], b, b + m, 0); static VideoTrack t; const char *q = get(b, b + m, "streamingData.adaptiveFormats"); if (q) { pick(q, b + m, 0, &t); pick(q, b + m, 1, &t); }
            char o[100]; words(get(b, b + m, "contents.0.title"), b + m, o, sizeof o); words(get(b, b + m, "playabilityStatus.reason"), b + m, o, 80); free(b); }
        printf("%s damaged replies, no trouble\n", v[3]); return 0;
    }
    const char *s = V1; cur = 0; Page *g = &pg[0]; g->kind = P_SEARCH; collect(g, s, s + strlen(s), 0); Item *i = g->it;
    num("items", g->n, 3); is("title", i[0].title, "Tom & \"Jerry\" !"); is("who", i[0].who, "Someone"); is("info", i[0].info, "37M views - 2 days ago"); is("length", i[0].len, "1:02:03"); is("channel", i[0].chan, "UC1234567890123456789012");
    num("kind", i[1].kind, 2); is("channel title", i[1].title, "A channel"); is("subscribers", i[1].info, "1M subscribers"); is("lockup", i[2].title, "Spring"); is("lockup who", i[2].who, "Who"); is("lockup info", i[2].info, "19M views - 7y ago"); is("lockup length", i[2].len, "7:45"); is("more", token, "TOK%3D");
    static VideoTrack t; s = FM; const char *e = s + strlen(s);
    qual = 240; num("240", pick(s, e, 0, &t), 240); is("address", t.url, "https://x/?a=1&b=2"); num("index", (int)t.index_end, 1133); qual = 144; pick(s, e, 0, &t); is("144", t.url, "p144"); qual = 360; pick(s, e, 0, &t); is("360", t.url, "p360"); pick(s, e, 1, &t); is("sound", t.url, "aac");
    char j[60] = ""; jput(j, 60, "say \"hi\" \\"); is("asking", j, "say \\\"hi\\\" \\\\");
    printf("%d wrong\n", bad); return bad != 0;
}
