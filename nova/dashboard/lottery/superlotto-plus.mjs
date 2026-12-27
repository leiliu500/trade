import {choose} from './math.mjs';

// For span r, there are 47-r placements of the endpoints. The other three
// numbers must lie strictly inside. This is the range of the order statistics.
const ways=r=>(47-r)*choose(r-1,3);
let mode=4;
for(let r=5;r<=46;r++)if(ways(r)>ways(mode))mode=r;

function select(index){
  const low=1+index(47-mode);
  let rank=index(choose(mode-1,3));
  // Combinatorial number system for the three zero-based interior positions.
  // Decode rank = C(z,3) + C(y,2) + C(x,1), with x < y < z.
  const numbers=[low,0,0,0,low+mode];
  let position=mode-2;
  for(let k=3;k>0;k--){
    while(choose(position,k)>rank)position--;
    numbers[k]=low+1+position;
    rank-=choose(position,k);
    position--;
  }
  return numbers;
}

function profile(numbers){
  const span=numbers[4]-numbers[0];
  return {
    value:String(span),ways:ways(span),
    formula:'(47 − '+span+') × C('+(span-1)+', 3)',
    detail:`The span is ${numbers[4]} − ${numbers[0]} = ${span}. There are ${47-span} possible endpoint pairs with this gap and ${span-1} numbers between each pair. Choose three of those interior numbers.`
  };
}

export default {
  id:'superlotto-plus',name:'SuperLotto Plus',main:47,bonus:27,label:'Mega',
  days:[3,6],draw:19*60+57,close:19*60+45,price:1,
  method:'span-v1',title:'Order statistics',stat:'High − low',event:'Same span',
  reasoning:`The most common span is ${mode}. The draw date selects an endpoint pair and a rank among the ${choose(mode-1,3).toLocaleString('en-US')} possible triples between them. The combinatorial number system converts that rank into three numbers.`,
  select,profile
};
