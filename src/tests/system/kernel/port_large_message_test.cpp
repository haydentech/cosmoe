/*
 * Copyright 2026, Cosmoe Project
 * Distributed under the terms of the MIT License.
 */

#include <OS.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int
main()
{
	const size_t size = 128 * 1024;
	port_id port = create_port(4, "large port message test");
	if (port < B_OK) {
		printf("create_port failed: %s\n", strerror(port));
		return 1;
	}

	void* sent = malloc(size);
	if (sent == NULL)
		return 1;
	void* received = malloc(size);
	if (received == NULL)
	{
		free(sent);
		delete_port(port);
		return 1;
	}

	bool valid = true;
	char inlineSent[64];
	char inlineReceived[64];
	memset(inlineSent, 0x33, sizeof(inlineSent));
	status_t inlineStatus = write_port(port, 4321, inlineSent,
		sizeof(inlineSent));
	int32 inlineCode = 0;
	ssize_t inlineSize = read_port(port, &inlineCode, inlineReceived,
		sizeof(inlineReceived));
	if (inlineStatus != B_OK || inlineSize != (ssize_t)sizeof(inlineReceived)
		|| inlineCode != 4321
		|| memcmp(inlineSent, inlineReceived, sizeof(inlineReceived)) != 0) {
		valid = false;
	}

	for (size_t pass = 0; pass < 2; pass++) {
		memset(sent, pass == 0 ? 0x5a : 0xa5, size);
		status_t status = write_port(port, 1234 + (int32)pass, sent, size);
		if (status != B_OK)
			valid = false;

		ssize_t queuedSize = port_buffer_size(port);
		if (queuedSize != (ssize_t)size)
			valid = false;

		int32 code = 0;
		ssize_t receivedSize = read_port(port, &code, received, size);
		if (receivedSize != (ssize_t)size
			|| code != 1234 + (int32)pass) {
			valid = false;
		} else {
			const unsigned char* bytes = (const unsigned char*)received;
			unsigned char expected = pass == 0 ? 0x5a : 0xa5;
			for (size_t i = 0; i < size; i++) {
				if (bytes[i] != expected) {
					valid = false;
					break;
				}
			}
		}
	}

	free(sent);
	free(received);
	delete_port(port);

	if (!valid) {
		printf("large port message was not transferred correctly\n");
		return 1;
	}

	printf("large port message test passed\n");
	return 0;
}
