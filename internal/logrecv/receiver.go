package logrecv

import (
	"context"
	"errors"
	"flag"
	"fmt"
	"io"
	"net"
	"strings"
)

func Run(ctx context.Context, args []string, out, errlog io.Writer) error {
	return run(ctx, args, out, errlog, (&net.ListenConfig{}).ListenPacket)
}

func run(ctx context.Context, args []string, out, errlog io.Writer, listen func(context.Context, string, string) (net.PacketConn, error)) error {
	flags := flag.NewFlagSet("ek-ra8p1-logs", flag.ContinueOnError)
	flags.SetOutput(errlog)
	address := flags.String("listen", "0.0.0.0:5514", "IPv4 address and UDP port")
	if err := flags.Parse(args); err != nil {
		return err
	}
	if flags.NArg() != 0 {
		return errors.New("unexpected positional arguments")
	}
	connection, err := listen(ctx, "udp4", *address)
	if err != nil {
		return err
	}
	defer connection.Close()
	stop := context.AfterFunc(ctx, func() { _ = connection.Close() })
	defer stop()
	if _, err := fmt.Fprintf(out, "Listening for syslog on %s\n", connection.LocalAddr()); err != nil {
		return err
	}
	packet := make([]byte, 65535)
	for {
		size, source, err := connection.ReadFrom(packet)
		if err != nil {
			if ctx.Err() != nil && errors.Is(err, net.ErrClosed) {
				return nil
			}
			return err
		}
		line := strings.TrimSpace(strings.ToValidUTF8(string(packet[:size]), "�"))
		if _, err := fmt.Fprintf(out, "%s %s\n", source, line); err != nil {
			return err
		}
	}
}
