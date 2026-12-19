export PATH=/bin:/sbin:/usr/bin:/usr/sbin
export HOME=/root
export TZ=Asia/Hong_Kong
export EDITOR=nano
export PAGER=less
[ -z "$TERM" ] && export TERM=linux
PS1='\[\e[1;32m\]sl7500c\[\e[0m\]:\[\e[1;34m\]\w\[\e[0m\]# '
alias ll='ls -la'
alias la='ls -A'
alias ..='cd ..'
alias ...='cd ../..'
HISTSIZE=1000
HISTFILE=/root/.bash_history
shopt -s histappend checkwinsize 2>/dev/null
