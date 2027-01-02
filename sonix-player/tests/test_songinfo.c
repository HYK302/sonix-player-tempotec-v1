// The song names Radio France and Radio Paradise give outside their streams.

#include "src/system/streaming/songinfo.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(const char *what, const char *body, const char *title, int wait) {
	char out[256] = "left over";
	int got = songinfo_parse(body, out, sizeof(out));
	if (strcmp(out, title) != 0 || got != wait) {
		failures++;
		fprintf(stderr, "FAIL %s: \"%s\" %d, not \"%s\" %d\n", what, out, got, title, wait);
	}
}

int main(void) {
	check("a song on FIP",
		  "{\"prev\":[{\"secondLine\":\"A \\u2022 B\",\"startTime\":1}],\"now\":{\"firstLine\":\"FIP\",\"secondLine\":"
		  "\"Sinclair, Zo\\u00e9 \\u2022 A kind of \\\"magic\\\"\",\"startTime\":1798728367,\"endTime\":1798728623},"
		  "\"next\":[],\"delayToRefresh\":60000}",
		  "Sinclair, Zo\xc3\xa9 - A kind of \"magic\"", 60);
	check("the motto between two songs",
		  "{\"prev\":[],\"now\":{\"firstLine\":\"FIP\",\"secondLine\":\"La radio la plus eclectique du monde\","
		  "\"startTime\":null,\"endTime\":null},\"next\":[],\"delayToRefresh\":10000}",
		  "", 10);
	check("a programme without an artist",
		  "{\"now\":{\"secondLine\":\"Le concert du soir\",\"startTime\":1798728367},\"delayToRefresh\":9000000}",
		  "Le concert du soir", SONGINFO_WAIT_MAX);
	check("a song on Radio Paradise",
		  "{\"time\":136,\"artist\":\"Tracy Chapman\",\"title\":\"Broken\",\"album\":\"Let It Rain\",\"year\":\"2002\"}",
		  "Tracy Chapman - Broken", 138);
	check("only a title", "{\"time\":-4,\"title\":\"Broken\"}", "Broken", SONGINFO_WAIT_MIN);
	check("an error page", "<html>502</html>", "", SONGINFO_WAIT_MIN);
	check("something else", "[1,2]", "", SONGINFO_WAIT_MIN);
	check("nothing", NULL, "", SONGINFO_WAIT_MIN);
	if (failures == 0) {
		printf("PASS songinfo\n");
	}
	return failures != 0;
}
