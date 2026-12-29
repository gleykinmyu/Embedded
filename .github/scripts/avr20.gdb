set pagination off
set confirm off
target sim
load
break *exit
commands
  silent
  if $r24 == 0 && $r25 == 0
    echo AVR test passed\n
    quit 0
  end
  info registers r24 r25
  quit 1
end
run
quit 1
