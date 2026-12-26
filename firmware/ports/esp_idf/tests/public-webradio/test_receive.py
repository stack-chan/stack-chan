import unittest
from contextlib import closing
from unittest.mock import MagicMock, patch

import receive


class ReceptionTests(unittest.TestCase):
    def connection(self, chunks):
        response = MagicMock(status=200)
        response.getheader.return_value = "audio/mpeg"
        response.read1.side_effect = chunks
        connection = MagicMock()
        connection.getresponse.return_value = closing(response)
        return connection, response

    def test_both_resources_are_closed_before_reconnect_pause(self):
        first, first_body = self.connection([b"a", b"b"])
        second, second_body = self.connection([b"c", b"d"])

        def pause(seconds):
            self.assertEqual(seconds, 3)
            first_body.close.assert_called_once()
            first.close.assert_called_once()
            second.request.assert_not_called()

        with (
            patch.object(receive.http.client, "HTTPConnection", side_effect=[first, second]),
            patch.object(receive.time, "monotonic", side_effect=[50, 80, 90, 120]),
            patch.object(receive.time, "sleep", side_effect=pause) as sleep,
        ):
            receive.main("fixture.invalid", "/stream")
        sleep.assert_called_once_with(3)
        second_body.close.assert_called_once()

    def test_delayed_headers_cannot_satisfy_reception_window(self):
        for chunks in ([b""], [b"a", b"b", b""]):
            with self.subTest(chunks=chunks):
                self.assert_delayed_headers_rejected(chunks)

    def assert_delayed_headers_rejected(self, chunks):
        connection, body = self.connection(chunks)
        clock = [0]

        def headers():
            clock[0] += 40
            return closing(body)

        def read(size):
            clock[0] += 1
            return next(blocks)

        blocks = iter(chunks)
        connection.getresponse.side_effect = headers
        body.read1.side_effect = read
        with (
            patch.object(receive.http.client, "HTTPConnection", return_value=connection),
            patch.object(receive.time, "monotonic", side_effect=lambda: clock[0]),
            self.assertRaises(EOFError),
        ):
            receive.receive(1, "fixture.invalid", "/stream")
        body.close.assert_called_once()
        connection.close.assert_called_once()


if __name__ == "__main__":
    unittest.main()
