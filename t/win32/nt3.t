BEGIN {
    chdir 't' if -d 't';
    require './test.pl';
}

use strict;
use warnings;
use Config;
BEGIN {
    plan skip_all => 'requires the experimental threaded NT3 Windows profile'
        unless $^O eq 'MSWin32'
            && $Config::Config{ccflags} =~ /-DPERL_WINDOWS_NT3\b/
            && $Config::Config{useithreads} eq 'define';
}
use IO::Socket::INET;
use IO::Socket::IP;
use File::Temp qw(tempdir);
use threads;
use Socket qw(AF_INET inet_pton inet_ntop);
use Win32;
my $temporary = tempdir(CLEANUP => 1);
my $data = "native Perl pipe\0binary\xff\n";
open my $pipe, '-|', $^X, '-e', 'binmode STDOUT;print pack(q(H*),q(6e6174697665205065726c20706970650062696e617279ff0a));exit 7' or die $!;
binmode($pipe);
is(do {local $/;<$pipe>},$data,'native child binary output');
ok(!close($pipe),'native child nonzero exit is propagated');
is($? >> 8,7,'native child exit status');
my @workers = map {threads->create(sub {
    for (1..12) {
        open my $fh,'-|',$^X,'-e','print q(child)' or return "open: $!";
        local $/;
        my $output=<$fh>;
        return 'output contamination' unless $output eq 'child';
        return "close: $!" unless close($fh);
    }
    return 'ok';
})} 1..2;
is($_->join(),'ok','threaded pipes execute the exact same interpreter') for @workers;
my $cycles=0;
for (1..80) {
    my $listener=IO::Socket::INET->new(LocalAddr=>'127.0.0.1',LocalPort=>0,Listen=>1,Proto=>'tcp') or die $!;
    my $client=IO::Socket::INET->new(PeerAddr=>'127.0.0.1',PeerPort=>$listener->sockport,Proto=>'tcp') or die $!;
    my $peer=$listener->accept or die $!;
    my $message="socket $_\0\xff\n";
    syswrite($client,$message)==length($message) or die "socket write: $!";
    my $received='';
    while (length($received)<length($message)) {
        my $n=sysread($peer,my $part,length($message)-length($received));
        die "socket read: $!" unless $n;
        $received.=$part;
    }
    die 'socket bytes changed' unless $received eq $message;
    close($client) or die "close client: $!";
    close($peer) or die "close peer: $!";
    close($listener) or die "close listener: $!";
    open my $file,'+>',"$temporary/reuse" or die $!;
    print {$file} 'ordinary file' or die $!;
    seek($file,0,0) or die $!;
    local $/;
    die 'file descriptor misclassified' unless <$file> eq 'ordinary file';
    close($file) or die $!;
    $cycles++;
}
is($cycles,80,'socket close/reopen and ordinary-file descriptor reuse');
is(unpack('H*',inet_pton(AF_INET,'255.255.255.255')),'ffffffff','IPv4 broadcast conversion');
is(inet_ntop(AF_INET,pack('C4',127,0,0,1)),'127.0.0.1','IPv4 text conversion');
ok(!defined(inet_pton(AF_INET,'256.0.0.1')),'invalid IPv4 octet rejected');
ok(!defined(inet_pton(AF_INET,'1.2.3')),'short IPv4 address rejected');
ok(!defined(inet_pton(AF_INET,'01.2.3.4')),'noncanonical IPv4 octet rejected');
my $udp=IO::Socket::INET->new(LocalAddr=>'127.0.0.1',LocalPort=>0,Proto=>'udp') or die $!;
my $sender=IO::Socket::INET->new(PeerAddr=>'127.0.0.1',PeerPort=>$udp->sockport,Proto=>'udp') or die $!;
my $packet="UDP\0packet";
my $sent=$sender->send($packet);
die "UDP send: $!" unless defined $sent;
is($sent,length($packet),'IPv4 UDP send');
my $received;
$udp->recv($received,128) or die "UDP receive: $!";
is($received,$packet,'IPv4 UDP binary data');
close($sender);close($udp);
# A failed Winsock 1 connect must not look successful when SO_ERROR is zero.
my @os=Win32::GetOSVersion();
my $deadline=$os[4]==2 && $os[1]==3 && $os[2]<50 ? 30 : 3;
for my $class(qw(IO::Socket::INET IO::Socket::IP)) {
    my $listener=IO::Socket::INET->new(LocalAddr=>'127.0.0.1',LocalPort=>0,Listen=>1,Proto=>'tcp') or die $!;
    my $port=$listener->sockport;
    close($listener) or die $!;
    my $failed=$class->new(PeerAddr=>'127.0.0.1',PeerPort=>$port,Proto=>'tcp',Family=>AF_INET,Timeout=>$deadline);
    my $error=0+$!;
    ok(!$failed,"$class closed port does not return an unconnected socket");
    cmp_ok($error,'!=',0,"$class failed connect reports an error");
    close($failed) if $failed;
}

done_testing;
