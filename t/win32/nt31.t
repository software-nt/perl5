BEGIN {
    chdir 't' if -d 't';
    require './test.pl';
}

use strict;
use warnings;
use Config;
BEGIN {
    plan skip_all => 'requires the experimental threaded NT3.1 profile'
        unless $^O eq 'MSWin32'
            && $Config::Config{ccflags} =~ /-DPERL_WINDOWS_NT31\b/
            && $Config::Config{useithreads} eq 'define';
}
use File::Temp qw(tempdir);
use Win32;
use POSIX qw(setlocale LC_ALL LC_CTYPE);
use Fcntl qw(SEEK_SET SEEK_CUR);
use IO::Socket::INET;
use Cwd qw(getcwd);

my @version=Win32::GetOSVersion();
is($version[4],2,'native NT platform identification');
ok($version[1]>=3,'native OS version available');
my $old=setlocale(LC_ALL);
is(setlocale(LC_ALL,'C'),'C','C locale is available');
is(setlocale(LC_CTYPE),'C','locale query after selection');
ok(defined(setlocale(LC_ALL,$old)),'original locale restored');
my $directory=tempdir(CLEANUP=>1);
my $path="$directory/position.bin";
open my $file,'+>:raw',$path or die $!;
my $position=3*1024*1024*1024+123;
is(0+sysseek($file,$position,SEEK_SET),$position,'seek beyond signed 32-bit file position');
is(0+sysseek($file,0,SEEK_CUR),$position,'query 64-bit descriptor position');
is(-s $path,0,'position probe did not allocate a multi-gigabyte guest file');
is(sysread($file,my $empty,1),0,'read at high position reaches EOF');
is(0+sysseek($file,0,SEEK_SET),0,'seek back after EOF');
is(syswrite($file,'content'),7,'write after EOF and reposition');
close($file) or die $!;
open $file,'<:raw',$path or die $!;
is(do {local $/;<$file>},'content','file bytes after positioning');
close($file) or die $!;
open $file,'<',$path or die $!;
ok(seek($file,4,SEEK_SET),'buffered seek');
is(tell($file),4,'buffered tell');
is(scalar <$file>,'ent','buffered read after positioning');
close($file) or die $!;
my $guid=Win32::GuidGen();
if ($version[1]==3 && $version[2]==10) {
    ok(!defined $guid,'unavailable COM GUID facility fails explicitly');
}
else {
    like($guid,qr/^\{[0-9A-Fa-f-]{36}\}$/,'native modern COM GUID facility remains available');
}
my $cleanup_directory='nt31-owned-cleanup-'.$$;
die 'fixture exists' if -e $cleanup_directory;
mkdir($cleanup_directory) or die $!;
chdir($cleanup_directory) or die $!;
mkdir('child') or die $!;
chdir('child') or die $!;
chdir('..') or die $!;
ok(rmdir('child'),'remove directory after leaving it') or diag("$! / $^E / ".getcwd());
chdir('..') or die $!;
ok(rmdir($cleanup_directory),'remove parent after leaving it') or diag("$! / $^E / ".getcwd());

my $listener=IO::Socket::INET->new(LocalAddr=>'127.0.0.1',LocalPort=>0,Listen=>1,Proto=>'tcp') or die $!;
my $client=IO::Socket::INET->new(PeerAddr=>'127.0.0.1',PeerPort=>$listener->sockport,Proto=>'tcp') or die $!;
my $peer=$listener->accept or die $!;
my $duplicate;
ok(open($duplicate,'<&',$peer),'duplicate a socket descriptor') or die "socket dup: $!";
close($peer) or die $!;
syswrite($client,'duplicate')==9 or die $!;
my $data='';
my $read=sysread($duplicate,$data,9);
is($read,9,'read from duplicate after closing original');
is($data,'duplicate','duplicated socket bytes');
close($duplicate);close($client);close($listener);
$listener=IO::Socket::INET->new(LocalAddr=>'127.0.0.1',LocalPort=>0,Listen=>1,Proto=>'tcp') or die $!;
$client=IO::Socket::INET->new(PeerAddr=>'127.0.0.1',PeerPort=>$listener->sockport,Proto=>'tcp') or die $!;
$peer=$listener->accept or die $!;
my $pid=fork();
ok(defined($pid),'fork with live sockets') if !defined($pid) || $pid;
die $! unless defined $pid;
if (!$pid) {
    close($client);close($listener);
    my $message='';
    my $n=sysread($peer,$message,4);
    exit 2 unless defined($n) && $n==4 && $message eq 'ping';
    exit 3 unless syswrite($peer,'ack')==3;
    close($peer);
    exit 0;
}
close($peer);
syswrite($client,'ping')==4 or die $!;
my $reply='';
sysread($client,$reply,3)==3 or die $!;
is($reply,'ack','forked interpreter exchanges socket data');
is(waitpid($pid,0),$pid,'socket child is reaped');
is($?>>8,0,'socket child exits successfully');
close($client);close($listener);


done_testing;
