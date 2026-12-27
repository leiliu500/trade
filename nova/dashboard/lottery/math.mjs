// The games use k <= 5 and n <= 70. All intermediate counts fit in exact integers.
export function choose(n,k){
  if(k<0||k>n)return 0;
  let count=1;
  for(let i=1;i<=k;i++)count=count*(n-i+1)/i;
  return count;
}

// Mulberry32 makes the same example reproducible on each browser. Reject the
// incomplete last interval before mapping a 32-bit word to [0, size).
function indexStream(key){
  let seed=0;
  for(const c of key)seed=(Math.imul(seed,31)+c.charCodeAt(0))|0;
  return size=>{
    const limit=2**32-(2**32%size);
    let word;
    do{
      seed=(seed+0x6D2B79F5)|0;
      let t=Math.imul(seed^(seed>>>15),seed|1);
      t^=t+Math.imul(t^(t>>>7),t|61);
      word=(t^(t>>>14))>>>0;
    }while(word>=limit);
    return word%size;
  };
}

export function drawPick(game,date){
  const key=game.id+':'+date;
  // Bonus selection never depends on which main numbers the algorithm chose
  // or how many random variates it consumed.
  return {id:game.id,date,method:game.method,
    numbers:game.select(indexStream(key+':main')),
    bonus:1+indexStream(key+':bonus')(game.bonus)};
}
