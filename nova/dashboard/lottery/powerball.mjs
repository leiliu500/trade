import {choose} from './math.mjs';

// Sampling 5 of 69 without replacement across three disjoint 23-ball bands.
// Every ordered count vector has multivariate hypergeometric mass ways/C(69,5).
const ways=counts=>counts.reduce((n,k)=>n*choose(23,k),1);
const patterns=[];
for(let a=0;a<=5;a++){
  for(let b=0;b<=5-a;b++)patterns.push([a,b,5-a-b]);
}
const peak=Math.max(...patterns.map(ways));
const modes=patterns.filter(counts=>ways(counts)===peak);

function select(index){
  const counts=modes[index(modes.length)];
  const numbers=[];
  // A partial Fisher–Yates shuffle samples the required count in each band.
  counts.forEach((count,band)=>{
    const pool=Array.from({length:23},(_,i)=>23*band+i+1);
    for(let i=0;i<count;i++){
      const j=i+index(pool.length-i);
      [pool[i],pool[j]]=[pool[j],pool[i]];
      numbers.push(pool[i]);
    }
  });
  return numbers.sort((a,b)=>a-b);
}

function profile(numbers){
  const counts=[0,0,0];
  for(const n of numbers)counts[Math.floor((n-1)/23)]++;
  return {
    value:counts.join(' · '),ways:ways(counts),
    formula:counts.map(k=>'C(23, '+k+')').join(' × '),
    detail:'The bands are 1–23, 24–46 and 47–69, in order. C(23, k) counts ways to choose k of 23 balls. Multiply the counts for all three bands.'
  };
}

export default {
  id:'powerball',name:'Powerball',main:69,bonus:26,label:'Powerball',
  days:[1,3,6],draw:19*60+59,close:19*60,price:2,
  method:'bands-v1',title:'Hypergeometric model',stat:'Band counts',event:'Same counts',
  reasoning:`The model counts sets for each of ${patterns.length} possible band splits. The draw date breaks a tie among the ${modes.length} most common splits. A partial shuffle selects numbers within each band.`,
  select,profile
};
