// Port of Benchmarks Game Python3 #2. See LICENSE.benchmarksgame.
// https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/nbody-python3-2.html
'use strict';
const bodies = [[[0.0, 0.0, 0.0], [0.0, 0.0, 0.0], 39.47841760435743], [[4.841431442464721, -1.1603200440274284, -0.10362204447112311], [0.606326392995832, 2.81198684491626, -0.02521836165988763], 0.03769367487038949], [[8.34336671824458, 4.124798564124305, -0.4035234171143214], [-1.0107743461787924, 1.8256623712304119, 0.008415761376584154], 0.011286326131968767], [[12.894369562139131, -15.111151401698631, -0.22330757889265573], [1.0827910064415354, 0.8687130181696082, -0.010832637401363636], 0.0017237240570597112], [[15.379697114850917, -25.919314609987964, 0.17925877295037118], [0.979090732243898, 0.5946989986476762, -0.034755955504078104], 0.0020336868699246304]].map(([r,v,m]) => [new Float64Array(r),new Float64Array(v),m]);
const pairs=[];
for(let i=0;i<bodies.length-1;i++)
    for(let j=i+1;j<bodies.length;j++) pairs.push([...bodies[i],...bodies[j]]);
function offsetMomentum(){
    let px=0,py=0,pz=0;
    for(const [r,[vx,vy,vz],m] of bodies){px-=vx*m;py-=vy*m;pz-=vz*m;}
    const [r,v,m]=bodies[0];v[0]=px/m;v[1]=py/m;v[2]=pz/m;
}
function energy(){
    let e=0;
    for(const [[x1,y1,z1],v1,m1,[x2,y2,z2],v2,m2] of pairs){
        const dx=x1-x2,dy=y1-y2,dz=z1-z2;
        e-=(m1*m2)/Math.sqrt(dx*dx+dy*dy+dz*dz);
    }
    for(const [r,[vx,vy,vz],m] of bodies) e+=m*(vx*vx+vy*vy+vz*vz)/2;
    console.log(e.toFixed(9));
}
function advance(dt,n){
    for(let i=0;i<n;i++){
        for(const [[x1,y1,z1],v1,m1,[x2,y2,z2],v2,m2] of pairs){
            const dx=x1-x2,dy=y1-y2,dz=z1-z2;
            const dist=Math.sqrt(dx*dx+dy*dy+dz*dz);
            const mag=dt/(dist*dist*dist),b1m=m1*mag,b2m=m2*mag;
            v1[0]-=dx*b2m;v1[1]-=dy*b2m;v1[2]-=dz*b2m;
            v2[2]+=dz*b1m;v2[1]+=dy*b1m;v2[0]+=dx*b1m;
        }
        for(const [r,[vx,vy,vz],m] of bodies){r[0]+=dt*vx;r[1]+=dt*vy;r[2]+=dt*vz;}
    }
}
const n=process.argv.length>2?Number(process.argv[2]):1000;
if(!Number.isInteger(n)||n<0||n>50000000) throw new Error('n must be in 0..50000000');
offsetMomentum();energy();advance(0.01,n);energy();
