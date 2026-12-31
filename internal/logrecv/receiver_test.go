package logrecv

import (
	"bufio"
	"bytes"
	"context"
	"errors"
	"io"
	"net"
	"strings"
	"testing"
	"time"
)

type fakeConn struct {
	net.PacketConn
	packets []string
	count   int
	closed  chan struct{}
	err     error
}

func (c *fakeConn) LocalAddr() net.Addr { return &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1), Port: 5514} }
func (c *fakeConn) ReadFrom(buf []byte) (int, net.Addr, error) {
	if c.count < len(c.packets) {
		n := copy(buf, c.packets[c.count])
		c.count++
		return n, c.LocalAddr(), nil
	}
	if c.err != nil {
		return 0, nil, c.err
	}
	<-c.closed
	return 0, nil, net.ErrClosed
}
func (c *fakeConn) Close() error {
	select {
	case <-c.closed:
	default:
		close(c.closed)
	}
	return nil
}

type failingWriter struct{}

func (failingWriter) Write([]byte) (int, error) { return 0, io.ErrClosedPipe }

func TestUnitReceiver(t *testing.T) {
	var out bytes.Buffer
	fake := &fakeConn{packets: []string{" test \xff\n"}, closed: make(chan struct{}), err: io.EOF}
	listen := func(_ context.Context, network, address string) (net.PacketConn, error) {
		if network != "udp4" || address != "0.0.0.0:5514" {
			t.Fatal(network, address)
		}
		return fake, nil
	}
	if err := run(t.Context(), nil, &out, io.Discard, listen); !errors.Is(err, io.EOF) {
		t.Fatal(err)
	}
	if out.String() != "Listening for syslog on 127.0.0.1:5514\n127.0.0.1:5514 test �\n" {
		t.Fatal(out.String())
	}
	for _, args := range [][]string{{"extra"}, {"--unsupported"}} {
		if err := run(t.Context(), args, io.Discard, io.Discard, listen); err == nil {
			t.Fatal("accepted malformed arguments")
		}
	}
	if err := run(t.Context(), nil, failingWriter{}, io.Discard, listen); !errors.Is(err, io.ErrClosedPipe) {
		t.Fatal(err)
	}
	if err := run(t.Context(), nil, &out, io.Discard, func(context.Context, string, string) (net.PacketConn, error) { return nil, io.ErrUnexpectedEOF }); !errors.Is(err, io.ErrUnexpectedEOF) {
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(t.Context())
	cancel()
	waiting := &fakeConn{closed: make(chan struct{})}
	if err := run(ctx, nil, io.Discard, io.Discard, func(context.Context, string, string) (net.PacketConn, error) { return waiting, nil }); err != nil {
		t.Fatal(err)
	}
}

func TestIntegrationReceiver(t *testing.T) {
	ctx, cancel := context.WithTimeout(t.Context(), 5*time.Second)
	defer cancel()
	reader, writer := io.Pipe()
	defer reader.Close()
	done := make(chan error, 1)
	go func() {
		err := Run(ctx, []string{"--listen", "127.0.0.1:0"}, writer, io.Discard)
		_ = writer.CloseWithError(err)
		done <- err
	}()
	scan := bufio.NewScanner(reader)
	if !scan.Scan() {
		t.Fatal(scan.Err())
	}
	address := strings.TrimPrefix(scan.Text(), "Listening for syslog on ")
	peer, err := net.Dial("udp4", address)
	if err != nil {
		t.Fatal(err)
	}
	defer peer.Close()
	if _, err := io.WriteString(peer, "Firmware 1.0.1 (awaiting confirmation)"); err != nil {
		t.Fatal(err)
	}
	if !scan.Scan() || !strings.HasSuffix(scan.Text(), " Firmware 1.0.1 (awaiting confirmation)") {
		t.Fatal(scan.Text(), scan.Err())
	}
	cancel()
	if err := <-done; err != nil {
		t.Fatal(err)
	}
	for _, args := range [][]string{{"extra"}, {"--unknown"}, {"--listen", "invalid"}} {
		if err := Run(t.Context(), args, io.Discard, io.Discard); err == nil {
			t.Fatal("accepted invalid arguments")
		}
	}
	if err := Run(t.Context(), []string{"--listen", "127.0.0.1:0"}, failingWriter{}, io.Discard); !errors.Is(err, io.ErrClosedPipe) {
		t.Fatal(err)
	}
}
